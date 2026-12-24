/*
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.
 
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 
 You should have received a copy of the GNU General Public License along
 with this program; if not, write to the Free Software Foundation, Inc.,
 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#ifndef __COMMON_MIDI_UTILS_H__
#define __COMMON_MIDI_UTILS_H__

/** @defgroup midi */

#include <wx/string.h>

// forward
namespace smf { class MidiFile; class MidiMessage; }

namespace AriaMaestosa
{
    
    class Sequence; // forward
    
    /**
      * @brief used to ease generating midi data
      * @param[out] midiSongData the contents of a midi file, to be released with free(). NULL on failure.
      * @ingroup midi
      */
    void allocAsMidiBytes(Sequence* sequence, bool selectionOnly, /*out*/int* songlength, /*out*/int* startTick, /*out*/char** midiSongData, /*out*/int* datalength, bool playing);
    
    /**
      * @brief write a midi file
      * @return whether the file was written. An empty song can't be exported.
      * @ingroup midi
      */
    bool exportMidiFile(Sequence* sequence, wxString filepath);
    
    /**
      * @brief converts an Aria sequence into a smf::MidiFile (from the midifile library)
      * @param[out] tracks must be a newly created object. Tracks are created as needed : track 0 contains the
      *                    tempo, time signatures, etc., then there is one track for each track of the sequence,
      *                    then a metronome track if applicable. Events use absolute ticks.
      * @param playing     whether the events are meant for playback (otherwise, for writing a midi file)
      * @return            false if there is nothing to play
      * @ingroup midi
      */
    bool makeMidiSequence(Sequence* sequence, /*out*/smf::MidiFile& tracks, bool selectionOnly,
                          /*out*/int* songLengthInTicks, /*out*/int* startTick, bool playing);
    
    /**
      * @return the tempo of a tempo event in BPM times 32, i.e. the tempo rounded to 1/32 BPM.
      *         (MIDI stores tempo as a whole amount of microseconds per beat, so most tempos are slightly off
      *         when converted back to BPM, e.g. 110 BPM is read back as 109.99991)
      * @ingroup midi
      */
    int getTempo32(const smf::MidiMessage& tempoEvent);
    
    /**
      * @return the value of a pitch bend event, in range [-8192, 8191]
      * @ingroup midi
      */
    int getPitchBendValue(const smf::MidiMessage& pitchBendEvent);
    
    /**
      * @brief For use with the controller editor, when entering tempo bends
      * @ingroup midi
      */
    float convertTempoBendToBPM(float val);
    
    float convertBPMToTempoBend(float tempo);
    
    /**
      * @ingroup midi
      * @return Time elapsed from start of song to given tick, in seconds
      */
    int getTimeAtTick(int tick, const Sequence* seq);
    
}

#endif
