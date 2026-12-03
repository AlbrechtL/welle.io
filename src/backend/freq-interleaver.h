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
 *
 */

#ifndef __FREQ_INTERLEAVER__
#define __FREQ_INTERLEAVER__
#include <cstdint>
#include <vector>
#include "dab-constants.h"

/**
 * \class FrequencyInterleaver
 * Implements frequency interleaving according to section 14.6
 * of the DAB standard
 */
class FrequencyInterleaver
{
    public:
        FrequencyInterleaver(const DABParams& param);
        int16_t mapIn(int16_t);
        const int16_t *table() const { return permTable.data(); }

    private:
        std::vector<int16_t> permTable;
};

#endif

