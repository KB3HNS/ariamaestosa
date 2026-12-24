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

#ifndef __MIDI_FILE_SEQUENCER_H__
#define __MIDI_FILE_SEQUENCER_H__

#include <vector>

namespace smf { class MidiEvent; class MidiFile; }

namespace AriaMaestosa
{
    /**
      * @brief Walks through all tracks of a smf::MidiFile simultaneously, in playback order
      *
      * The midifile library only stores, reads and writes events; this class adds what is needed to play them.
      * In addition to the events found in the file, a "beat marker" is reported on every quarter note, so
      * that playback position can be updated regularly even where the song contains no event.
      *
      * Events of a given track are always returned in the order in which they are stored. No memory is
      * allocated after construction, so this may be used from a realtime audio thread.
      *
      * @note the MidiFile is not copied: it must use absolute ticks, must outlive this object, and must not be
      *       modified while this object is in use.
      * @ingroup midi.players
      */
    class MidiFileSequencer
    {
        const smf::MidiFile& m_file;
        
        /** For each track, index of the next event to return */
        std::vector<int> m_next_event;
        
        /** Track that contains the next event, or -1 if all events were returned */
        int m_next_track;
        
        int    m_current_tick;
        double m_current_time_ms;
        int    m_next_beat_tick;
        double m_bpm;
        
        void findNextTrack();
        
    public:
        
        explicit MidiFileSequencer(const smf::MidiFile& file);
        
        void goToStart();
        
        /** @brief Skip all events that occur before the given time. Going backwards is supported. */
        void goToTimeMs(double time_ms);
        
        /** @return the tick of the last event returned by getNextEvent */
        int getCurrentTick() const { return m_current_tick; }
        
        /** @return false if there are no more events, in which case the output argument is left untouched */
        bool getNextEventTick(/*out*/ int* tick) const;
        
        /** @return false if there are no more events, in which case the output argument is left untouched */
        bool getNextEventTimeMs(/*out*/ double* time_ms) const;
        
        /**
          * @brief Get the next event and move past it
          * @param[out] track   index of the track that contains the event (0 for beat markers)
          * @param[out] event   the event, or NULL if this is a beat marker
          * @return false if there are no more events, in which case the output arguments are left untouched
          */
        bool getNextEvent(/*out*/ int* track, /*out*/ const smf::MidiEvent** event);
    };
}

#endif
