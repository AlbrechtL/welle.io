/*
 *    Copyright (C) 2018
 *    Matthias P. Braendli (matthias.braendli@mpb.li)
 *
 *    Copyright (C) 2013
 *    Jan van Katwijk (J.vanKatwijk@gmail.com)
 *    Lazy Chair Programming
 *
 *    This file is part of the SDR-J (JSDR).
 *    SDR-J is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    SDR-J is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with SDR-J; if not, write to the Free Software
 *    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */
#include <algorithm>
#include <iostream>
#include "dab-constants.h"
#include "msc-handler.h"
#include "dab-virtual.h"
#include "dab-audio.h"
#include "spi-decoder.h"

//  Interface program for processing the MSC.
//  Merely a dispatcher for the selected service
//
//  The ofdm processor assumes the existence of an msc-handler, whether
//  a service is selected or not.

#define CUSize  (4 * 16)
namespace {
// FIG 0/1 supplies these values. Validate before constructing a decoder or
// using them as a slice into the CIF, including during reconfiguration.
bool fitsInCif(const Subchannel& sub)
{
    return sub.length > 0 && sub.length <= 864 &&
        sub.startAddr >= 0 && sub.startAddr <= 864 - sub.length;
}
}

//  Note CIF counts from 0 .. 3
MscHandler::MscHandler(
        const DABParams& p,
        bool show_crcErrors) :
    bitsperBlock(2 * p.K),
    show_crcErrors(show_crcErrors),
    cifVector(864 * CUSize)
{
    if (p.dabMode == 4) {  // 2 CIFS per 76 blocks
        numberofblocksperCIF = 36;
    }
    else {
        if (p.dabMode == 1) {  // 4 CIFS per 76 blocks
            numberofblocksperCIF = 18;
        }
        else {
            if (p.dabMode == 2)  // 1 CIF per 76 blocks
                numberofblocksperCIF = 72;
            else            // shouldnot/cannot happen
                numberofblocksperCIF = 18;
        }
    }
}

bool MscHandler::addSubchannel(
        ProgrammeHandlerInterface& handler,
        AudioServiceComponentType ascty,
        const std::string& dumpFileName,
        const Subchannel& sub)
{
    std::lock_guard<std::mutex> lock(mutex);

    if (!fitsInCif(sub))
        return false;

    // check not already in list
    for (const auto& stream : streams) {
        if (stream.subCh.subChId == sub.subChId) {
            return true;
        }
    }

    SelectedStream s(sub, true);

    s.createHandler = [ascty, &handler, dumpFileName](const Subchannel& sub) {
        return std::make_shared<DabAudio>(
                ascty,
                sub.length * CUSize,
                sub.bitrate(),
                sub.protectionSettings,
                handler,
                dumpFileName);
    };
    s.dabHandler = s.createHandler(sub);

    streams.push_back(std::move(s));

    work_to_be_done = true;
    return true;
}

bool MscHandler::addDataSubchannel(
        DataServiceHandlerInterface& handler,
        uint16_t packetAddress,
        bool dataGroups,
        const std::string& dumpFileName,
        const Subchannel& sub)
{
    std::lock_guard<std::mutex> lock(mutex);

    if (!fitsInCif(sub))
        return false;

    // check not already in list
    for (const auto& stream : streams) {
        if (stream.subCh.subChId == sub.subChId) {
            return true;
        }
    }

    SelectedStream s(sub, false);

    s.createHandler = [packetAddress, dataGroups, &handler, dumpFileName](const Subchannel& sub) {
        return std::make_shared<DabAudio>(
                sub.length * CUSize,
                sub.bitrate(),
                sub.protectionSettings,
                std::make_unique<SpiDecoder>(
                    sub.bitrate(), packetAddress, dataGroups, handler, dumpFileName));
    };
    s.dabHandler = s.createHandler(sub);

    streams.push_back(std::move(s));

    work_to_be_done = true;
    return true;
}

bool MscHandler::removeSubchannel(const Subchannel& sub)
{
    std::lock_guard<std::mutex> lock(mutex);

    auto it = std::find_if(streams.begin(), streams.end(),
            [&](const SelectedStream& stream) {
                return stream.subCh.subChId == sub.subChId;
            } );

    if (it != streams.end()) {
        streams.erase(it);
        return true;
    }

    return false;
}

//  add blocks. First is (should be) block 5, last is (should be) 76
//  Note that this method is called from within the ofdm-processor thread
//  while the set_xxx methods are called from within the
//  gui thread
//
//  Any change in the selected service will only be active
//  during the next processMscBlock call.
void MscHandler::processMscBlock(const softbit_t *fbits, int16_t blkno)
{
    std::lock_guard<std::mutex> lock(mutex);

    if (!work_to_be_done)
        return;

    int16_t currentblk = (blkno - 4) % numberofblocksperCIF;
    int16_t cifIndex = (blkno - 4) / numberofblocksperCIF;

    //  and the normal operation is:
    memcpy(&cifVector[currentblk * bitsperBlock], fbits, bitsperBlock * sizeof(softbit_t));

    if (currentblk < numberofblocksperCIF - 1)
        return;

    //  OK, now we have a full CIF
    blkCount = 0;
    cifCount = (cifCount + 1) & 03;

    if (cifIndex == reconfigurationCifIndex) {
        applyReconfiguration();
    }

    for (auto& stream : streams) {
        softbit_t *myBegin = &cifVector[stream.subCh.startAddr * CUSize];

        if (stream.dabHandler) {
            (void)stream.dabHandler->process(myBegin, stream.subCh.length * CUSize);
        }
        else {
            throw std::logic_error("No dabHandler!");
        }
    }
}

void MscHandler::reconfigure(int16_t cifIndex, const std::vector<Subchannel>& subChannels)
{
    std::lock_guard<std::mutex> lock(mutex);
    if (streams.empty()) {
        return;
    }

    // The FIC of a transmission frame is processed before its CIFs
    reconfigurationCifIndex = cifIndex;
    reconfigurationSubChannels = subChannels;
}

void MscHandler::applyReconfiguration()
{
    for (auto& stream : streams) {
        const auto newSubCh = std::find_if(
                reconfigurationSubChannels.begin(), reconfigurationSubChannels.end(),
                [&](const Subchannel& sub) { return sub.subChId == stream.subCh.subChId; });
        if (newSubCh == reconfigurationSubChannels.end() || !fitsInCif(*newSubCh)) {
            continue;
        }

        const auto& oldPs = stream.subCh.protectionSettings;
        const auto& newPs = newSubCh->protectionSettings;
        const bool sameCoding = stream.subCh.length == newSubCh->length and
            oldPs.shortForm == newPs.shortForm and
            (oldPs.shortForm ?
                oldPs.uepTableIndex == newPs.uepTableIndex :
                oldPs.eepProfile == newPs.eepProfile and oldPs.eepLevel == newPs.eepLevel);

        if (not sameCoding) {
            // The time interleaving and the decoder depend on the
            // size and protection: start a new decoder
            std::clog << "msc-handler: subchannel " << stream.subCh.subChId <<
                " changed from " << stream.subCh.bitrate() << " kbit/s " << stream.subCh.protection() <<
                " to " << newSubCh->bitrate() << " kbit/s " << newSubCh->protection() << std::endl;
            stream.dabHandler = stream.createHandler(*newSubCh);
        }

        stream.subCh = *newSubCh;
    }

    reconfigurationCifIndex = -1;
    reconfigurationSubChannels.clear();
}

void MscHandler::stopProcessing()
{
    std::lock_guard<std::mutex> lock(mutex);
    work_to_be_done = false;
    streams.clear();
    reconfigurationCifIndex = -1;
    reconfigurationSubChannels.clear();
}

void MscHandler::stopAudioProcessing()
{
    std::lock_guard<std::mutex> lock(mutex);
    streams.remove_if([](const SelectedStream& stream) { return stream.isAudio; });
    work_to_be_done = !streams.empty();
}

