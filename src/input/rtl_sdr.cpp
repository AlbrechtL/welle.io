/*
 *    Copyright (C) 2018
 *    Matthias P. Braendli (matthias.braendli@mpb.li)
 *
 *    Copyright (C) 2017
 *    Albrecht Lohofener (albrechtloh@gmx.de)
 *
 *    This file is based on SDR-J
 *    Copyright (C) 2010, 2011, 2012, 2013
 *    Jan van Katwijk (J.vanKatwijk@gmail.com)
 *
 *    This file is part of the welle.io.
 *    Many of the ideas as implemented in welle.io are derived from
 *    other work, made available through the GNU general Public License.
 *    All copyrights of the original authors are recognized.
 *
 *    welle.io is free software; you can redistribute it and/or modify
 *    it under the terms of the GNU General Public License as published by
 *    the Free Software Foundation; either version 2 of the License, or
 *    (at your option) any later version.
 *
 *    welle.io is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with welle.io; if not, write to the Free Software
 *    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

#include <iostream>
#include <exception>

#include "rtl_sdr.h"

// For Qt translation if Qt is existing
#ifdef QT_CORE_LIB
    #include <QtGlobal>
#else
    #define QT_TRANSLATE_NOOP(x,y) (y)
#endif

#define READLEN_DEFAULT 8192

// Fallback if function is not defined in shared lib. MSVC has no weak
// symbols; the Windows build uses an rtl-sdr that has the function.
#if !defined(_MSC_VER)
int __attribute__((weak)) rtlsdr_set_bias_tee(rtlsdr_dev_t *dev, int on)
{
    (void) dev;
    (void) on;
    std::clog << "RTL_SDR: " << "Error: rtlsdr_set_bias_tee() not defined!" << std::endl;
    return false;
}
#endif

CRTL_SDR::CRTL_SDR(RadioControllerInterface& radioController) :
    radioController(radioController),
    sampleBuffer(1024 * 1024),
    spectrumSampleBuffer(8192)
{
    open_device();
}

void CRTL_SDR::open_device()
{
    int ret = 0;

    std::clog << "RTL_SDR: " << "Open rtl-sdr" << std::endl;

    // Get all devices
    uint32_t deviceCount = rtlsdr_get_device_count();
    if (deviceCount == 0) {
        std::clog << "RTL_SDR: " << "No devices found" << std::endl;
        throw 0;
    }
    else {
        std::clog << "RTL_SDR: " << "Found " << deviceCount << " devices. Uses the first working one" << std::endl;
    }

    //	Iterate over all found rtl-sdr devices and try to open it. Stops if one device is successful opened.
    for(uint32_t i=0; i<deviceCount; i++) {
        ret = rtlsdr_open(&device, i);
        if (ret >= 0) {
            std::clog << "RTL_SDR: " << " Opening rtl-sdr device" << i << std::endl;
            break;
        }
    }

    if (ret < 0) {
        std::clog << "RTL_SDR: " << " Opening rtl-sdr failed" << std::endl;
        throw 0;
    }

    // Set sample rate
    ret = rtlsdr_set_sample_rate(device, INPUT_RATE);
    if (ret < 0) {
        std::clog << "RTL_SDR: " << " Setting sample rate failed" << std::endl;
        throw 0;
    }

    // Get tuner gains
    uint32_t gainsCount = rtlsdr_get_tuner_gains(device, NULL);
    std::clog << "RTL_SDR: " << " Supported gain values" << gainsCount << std::endl;
    gains.resize(gainsCount);
    gainsCount = rtlsdr_get_tuner_gains(device, gains.data());

    gainsDb.clear();
    for (int i = gainsCount; i > 0; i--) {
        std::clog << "RTL_SDR: " << " gain " << (gains[i - 1] / 10.0) << std::endl;
    }
    for (uint32_t i = 0; i < gainsCount; i++) {
        gainsDb.push_back(gains[i] / 10.0f);
    }

    // Always use manual gain, the AGC is implemented in software
    rtlsdr_set_tuner_gain_mode(device, 1);

    // The digital AGC of the RTL2832 would change the level behind the
    // software AGC
    rtlsdr_set_agc_mode(device, 0);

    // Enable AGC by default, it starts in the middle of the gain table
    setAgc(true);
    if (!gains.empty()) {
        setGain(gains.size() / 2);
    }

    rtlsdrUnplugged = false;
}

CRTL_SDR::~CRTL_SDR(void)
{
    stop();

    rtlsdr_close(device);
}

void CRTL_SDR::setFrequency(int frequency)
{
    stop();
    this->frequency = frequency;
    restart();
}

int CRTL_SDR::getFrequency(void) const
{
    return frequency;
}

bool CRTL_SDR::restart(void)
{
    int ret;

    if(rtlsdrUnplugged) {
        try {
            open_device();
        } catch (...) {
            // An error occurred. Maybe the device isn't present.
            radioController.onMessage(message_level_t::Error, QT_TRANSLATE_NOOP("CRadioController", "Error opening RTL-SDR. See log for details."));
            return false;
        }
    }

    if (rtlsdrRunning) {
        return true;
    }

    sampleBuffer.FlushRingBuffer();
    spectrumSampleBuffer.FlushRingBuffer();
    ret = rtlsdr_reset_buffer(device);
    if (ret < 0)
        return false;

    rtlsdr_set_center_freq(device, frequency + frequencyOffset);
    agc.reset();
    rtlsdrRunning = true;
    {
        std::lock_guard<std::mutex> lock(rtlsdrStartMutex);
        rtlsdrAsyncStarted = false;
    }

    rtlsdrReaderActive = true;
    rtlsdrThread = std::thread(&CRTL_SDR::rtlsdr_read_async_wrapper, this);
    agcThread = std::thread(&CRTL_SDR::agc_timer_thread, this);

    {
        std::unique_lock<std::mutex> lock(rtlsdrStartMutex);
        if (!rtlsdrStartCv.wait_for(lock, std::chrono::seconds(1), [this] { return rtlsdrAsyncStarted; })) {
            std::clog << "RTL_SDR: " << "Async reader did not start in time" << std::endl;
            lock.unlock();
            stop();
            return false;
        }
    }

    return true;
}

bool CRTL_SDR::is_ok(void)
{
    return not rtlsdrUnplugged;
}

void CRTL_SDR::stop(void)
{
    if (not rtlsdrRunning)
        return;

    rtlsdrRunning = false;

    // rtlsdr_cancel_async() is a no-op until rtlsdr_read_async() runs its
    // loop; a single call right after restart() is lost and join() hangs
    while (rtlsdrReaderActive) {
        rtlsdr_cancel_async(device);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (rtlsdrThread.joinable()) {
        rtlsdrThread.join();
    }

    if (agcThread.joinable()) {
        agcThread.join();
    }
}

float CRTL_SDR::getGain() const
{
    return currentGain / 10.0;
}

int CRTL_SDR::getGainIndex() const
{
    return currentGainIndex;
}

float CRTL_SDR::setGain(int gain_index)
{
    if ((size_t)gain_index >= gains.size()) {
        std::clog << "RTL_SDR: " << "Unknown gain count" << gain_index << std::endl;
        return 0;
    }

    std::lock_guard<std::mutex> lock(deviceMutex);

    currentGainIndex = gain_index;
    currentGain = gains[gain_index];

    //std::clog << "RTL_SDR: " << "Set gain to" << currentGain / 10.0 << "db" << std::endl;

    int ret = rtlsdr_set_tuner_gain(device, currentGain);
    if (ret != 0) {
        std::clog << "RTL_SDR: " << "Setting gain failed" << std::endl;
    }
    agc.gainChanged();

    return currentGain / 10.0;
}

int CRTL_SDR::getGainCount()
{
    return gains.size() - 1;
}

void CRTL_SDR::setAgc(bool AGC)
{
    if (AGC == true) {
        isAGC = true;
    }
    else {
        isAGC = false;
        setGain(currentGainIndex);
    }
}

bool CRTL_SDR::setDeviceParam(DeviceParam param, int value)
{
    switch(param) {
        case DeviceParam::BiasTee:
        {
            std::clog << "RTL_SDR: "<< "Set bias tee to " << value << std::endl;
            rtlsdr_set_bias_tee(device, value);
        }
        return true;

        default: std::runtime_error("Unsupported device parameter");
    }

    return false;
}

std::string CRTL_SDR::getDescription()
{
    char manufact[256] = {0};
    char product[256] = {0};
    char serial[256] = {0};

    rtlsdr_get_usb_strings(device, manufact, product, serial);

    std::string name;
    name += manufact;
    name += ", ";
    name += product;
    name += ", ";
    name += serial;
    return name;
}

CDeviceID CRTL_SDR::getID()
{
    return CDeviceID::RTL_SDR;
}

void CRTL_SDR::agc_timer_thread(void)
{
    while (rtlsdrRunning && not rtlsdrUnplugged) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));

        if (isAGC) {
            const int gainIndex = currentGainIndex;
            const int newGainIndex = agc.nextGainIndex(gainsDb, gainIndex);
            if (newGainIndex != gainIndex) {
                setGain(newGainIndex);
            }
        }
        else { // AGC is off
            if (agc.overloaded()) {
                std::string Text = QT_TRANSLATE_NOOP("CRadioController", "ADC overload. Maybe you are using a too high gain.");
                std::clog << "RTL_SDR: " << Text << std::endl;
                radioController.onMessage(message_level_t::Information, Text);
            }
        }
    }
}

int32_t CRTL_SDR::getSamples(DSPCOMPLEX *buffer, int32_t size)
{
    std::vector<uint8_t> tempBuffer(2 * size);

    int32_t amount = sampleBuffer.getDataFromBuffer(tempBuffer.data(), 2 * size);

    // Normalise samples
    for (int i = 0; i < amount / 2; i++) {
        buffer[i] = DSPCOMPLEX(
                (float(tempBuffer[2 * i] - 128)) / 128.0,
                (float(tempBuffer[2 * i + 1] - 128)) / 128.0);
    }

    return amount / 2;
}

std::vector<DSPCOMPLEX> CRTL_SDR::getSpectrumSamples(int size)
{
    std::vector<uint8_t> tempBuffer(2 * size);

    // Get samples
    int32_t amount = spectrumSampleBuffer.getDataFromBuffer(
            tempBuffer.data(), 2 * size);

    std::vector<DSPCOMPLEX> buffer(amount / 2);

    // Convert samples into generic format
    for (int i = 0; i < amount / 2; i++) {
        buffer[i] = DSPCOMPLEX(
                (float(tempBuffer[2 * i] - 128)) / 128.0,
                (float(tempBuffer[2 * i + 1] - 128)) / 128.0);
    }

    return buffer;
}

int32_t CRTL_SDR::getSamplesToRead(void)
{
    return sampleBuffer.GetRingBufferReadAvailable() / 2;
}

void CRTL_SDR::reset(void)
{
    sampleBuffer.FlushRingBuffer();
}

void CRTL_SDR::rtlsdr_read_callback(uint8_t* buf, uint32_t len, void* ctx)
{
    if (ctx) {
        CRTL_SDR *rtlsdr = (CRTL_SDR*)ctx;

        if (len != READLEN_DEFAULT) {
            std::clog << "RTL_SDR: " << "Short read" << std::endl;
            return;
        }

        int32_t tmp = rtlsdr->sampleBuffer.putDataIntoBuffer(buf, len);
        if ((len - tmp) > 0)
            rtlsdr->sampleCounter += len - tmp;

        rtlsdr->spectrumSampleBuffer.putDataIntoBuffer(buf, len);
        rtlsdr->putIntoRecordBuffer(*buf, len);

        // Level measurement of the software AGC
        rtlsdr->agc.process(buf, len);
    }
    else {
        std::clog << "RTL_SDR: " << "ERROR no ctx in RTLSDR callback" << std::endl;
    }
}

void CRTL_SDR::rtlsdr_read_async_wrapper()
{
    std::clog << "RTL_SDR: " << "Start rtlsdr_read_async_wrapper() thread" << std::endl;
    {
        std::lock_guard<std::mutex> lock(rtlsdrStartMutex);
        rtlsdrAsyncStarted = true;
    }
    rtlsdrStartCv.notify_all();
    rtlsdr_read_async(device,
                      (rtlsdr_read_async_cb_t)&CRTL_SDR::rtlsdr_read_callback,
                      (void*)this, 0, READLEN_DEFAULT);
    rtlsdrReaderActive = false;

    if(rtlsdrRunning) {
        radioController.onMessage(message_level_t::Error, QT_TRANSLATE_NOOP("CRadioController", "RTL-SDR is unplugged."));
        rtlsdrUnplugged = true;
    }

    std::clog << "RTL_SDR: " << "End rtlsdr_read_async_wrapper() thread" << std::endl;
}
