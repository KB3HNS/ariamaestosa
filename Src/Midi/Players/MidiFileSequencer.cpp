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

#include "Midi/Players/MidiFileSequencer.h"
#include "Midi/CommonMidiUtils.h"
#include "UnitTest.h"
#include "Utils.h"

#include "MidiFile.h"

using namespace AriaMaestosa;

namespace
{
    /** Tempo to use until a tempo event is met, as per the MIDI standard */
    const double DEFAULT_BPM = 120.0;
}

// ----------------------------------------------------------------------------------------------------------

MidiFileSequencer::MidiFileSequencer(const smf::MidiFile& file) : m_file(file), m_next_event(file.getNumTracks(), 0)
{
    ASSERT(file.isAbsoluteTicks());
    ASSERT_E(file.getTicksPerQuarterNote(), >, 0);
    goToStart();
}

// ----------------------------------------------------------------------------------------------------------

void MidiFileSequencer::goToStart()
{
    for (unsigned int n = 0; n < m_next_event.size(); n++) m_next_event[n] = 0;
    
    m_next_track      = 0;
    m_current_tick    = 0;
    m_current_time_ms = 0.0;
    m_next_beat_tick  = m_file.getTicksPerQuarterNote();
    m_bpm             = DEFAULT_BPM;
    findNextTrack();
}

// ----------------------------------------------------------------------------------------------------------

void MidiFileSequencer::findNextTrack()
{
    const int trackAmount = m_next_event.size();
    const int previousTrack = m_next_track;
    int minTick = 0;
    m_next_track = -1;
    
    // Start looking from the track that follows the current one, so that tracks which have events at
    // the same tick take turns
    for (int n = 1; n <= trackAmount; n++)
    {
        const int track = (previousTrack + n) % trackAmount;
        if (m_next_event[track] >= m_file[track].size()) continue; // end of track reached
        
        const int tick = m_file[track][m_next_event[track]].tick;
        if (m_next_track == -1 or tick < minTick)
        {
            minTick = tick;
            m_next_track = track;
        }
    }
}

// ----------------------------------------------------------------------------------------------------------

void MidiFileSequencer::goToTimeMs(double time_ms)
{
    if (time_ms <= 0.0 or time_ms < m_current_time_ms) goToStart();
    
    double next_time_ms;
    int track;
    const smf::MidiEvent* event;
    while (getNextEventTimeMs(&next_time_ms) and next_time_ms < time_ms)
    {
        getNextEvent(&track, &event);
    }
}

// ----------------------------------------------------------------------------------------------------------

bool MidiFileSequencer::getNextEventTick(int* tick) const
{
    if (m_next_track == -1) return false;
    
    const int eventTick = m_file[m_next_track][m_next_event[m_next_track]].tick;
    *tick = (eventTick < m_next_beat_tick ? eventTick : m_next_beat_tick);
    return true;
}

// ----------------------------------------------------------------------------------------------------------

bool MidiFileSequencer::getNextEventTimeMs(double* time_ms) const
{
    int tick;
    if (not getNextEventTick(&tick)) return false;
    
    const double ms_per_tick = 60000.0 / (m_bpm * m_file.getTicksPerQuarterNote());
    
    // When looping, the event that marks the end of the song may be stored after events that occur later.
    // Never go back in time in this case.
    const int delta = (tick > m_current_tick ? tick - m_current_tick : 0);
    *time_ms = m_current_time_ms + delta*ms_per_tick;
    return true;
}

// ----------------------------------------------------------------------------------------------------------

bool MidiFileSequencer::getNextEvent(int* track, const smf::MidiEvent** event)
{
    if (m_next_track == -1) return false;
    
    double time_ms;
    int tick;
    getNextEventTimeMs(&time_ms);
    getNextEventTick(&tick);
    m_current_time_ms = time_ms;
    if (tick > m_current_tick) m_current_tick = tick;
    
    const smf::MidiEvent& next = m_file[m_next_track][m_next_event[m_next_track]];
    
    if (m_next_beat_tick <= next.tick)
    {
        *track = 0;
        *event = NULL;
        m_next_beat_tick += m_file.getTicksPerQuarterNote();
        return true;
    }
    
    *track = m_next_track;
    *event = &next;
    
    // Track 0 is the one that holds tempo changes
    if (m_next_track == 0 and next.isTempo())
    {
        m_bpm = getTempo32(next)/32.0;
        if (m_bpm < 1.0) m_bpm = DEFAULT_BPM;
    }
    
    m_next_event[m_next_track]++;
    findNextTrack();
    return true;
}

// ----------------------------------------------------------------------------------------------------------

namespace TestMidiFileSequencer
{
    using namespace AriaMaestosa;

    UNIT_TEST( TestOrderAndBeats )
    {
        smf::MidiFile file;
        file.setTicksPerQuarterNote(100);
        file.addTracks(2);
        file.addNoteOn (1, 0,   0, 60, 100);
        file.addNoteOff(1, 150, 0, 60, 0);
        file.addNoteOn (2, 50,  1, 70, 100);
        file.addNoteOff(2, 200, 1, 70, 0);
        
        MidiFileSequencer sequencer(file);
        
        const int expected_tick[]  = {0, 50, 100, 150, 200, 200};
        const int expected_track[] = {1, 2,  0,   1,   0,   2};
        const bool expected_beat[] = {false, false, true, false, true, false};
        
        // Do it twice, to test going back to the start
        for (int pass = 0; pass < 2; pass++)
        {
            for (int n = 0; n < 6; n++)
            {
                int tick = -1, track = -1;
                const smf::MidiEvent* event = NULL;
                require(sequencer.getNextEventTick(&tick), "there are events left");
                require(sequencer.getNextEvent(&track, &event), "there are events left");
                require_e(tick, ==, expected_tick[n], "events are sorted by tick");
                require_e(track, ==, expected_track[n], "the event comes from the right track");
                require_e((event == NULL), ==, expected_beat[n], "beat markers are found on quarter notes");
                require_e(sequencer.getCurrentTick(), ==, tick, "current tick is updated");
            }
            
            int tick = -1, track = -1;
            const smf::MidiEvent* event = NULL;
            require(not sequencer.getNextEventTick(&tick), "the end was reached");
            require(not sequencer.getNextEvent(&track, &event), "the end was reached");
            sequencer.goToTimeMs(0);
        }
    }

    UNIT_TEST( TestTempoAndSeek )
    {
        smf::MidiFile file;
        file.setTicksPerQuarterNote(100);
        file.addTrack();
        file.addTempo(0, 100, 60);
        file.addNoteOn (1, 100, 0, 60, 100);
        file.addNoteOff(1, 150, 0, 60, 0);
        
        MidiFileSequencer sequencer(file);
        double time_ms = -1;
        
        // One beat at the default 120 BPM, then half a beat at 60 BPM
        sequencer.goToTimeMs(600);
        require(sequencer.getNextEventTimeMs(&time_ms), "there are events left");
        require(time_ms > 999.0 and time_ms < 1001.0, "tempo changes are considered");
        
        sequencer.goToTimeMs(400);
        require(sequencer.getNextEventTimeMs(&time_ms), "there are events left");
        require(time_ms > 499.0 and time_ms < 501.0, "it is possible to go back");
        
        sequencer.goToTimeMs(2000);
        require(not sequencer.getNextEventTimeMs(&time_ms), "there is nothing left past the end");
    }

    UNIT_TEST( TestUnorderedEvents )
    {
        smf::MidiFile file;
        file.setTicksPerQuarterNote(100);
        file.addNoteOn(0, 90, 0, 60, 100);
        file.addController(0, 50, 0, 127, 0);
        file.addNoteOff(0, 95, 0, 60, 0);
        
        MidiFileSequencer sequencer(file);
        double previous_ms = 0, time_ms = 0;
        int count = 0, track;
        const smf::MidiEvent* event;
        while (sequencer.getNextEventTimeMs(&time_ms) and sequencer.getNextEvent(&track, &event))
        {
            require(time_ms >= previous_ms, "time never goes back");
            previous_ms = time_ms;
            count++;
        }
        require_e(count, ==, 3, "all events are returned");
        require(time_ms > 474.0 and time_ms < 476.0, "time remains right after an unordered event");
        require_e(sequencer.getCurrentTick(), ==, 95, "tick is right after an unordered event");
    }

    UNIT_TEST( TestNoEvents )
    {
        smf::MidiFile file;
        MidiFileSequencer sequencer(file);
        int tick = -1;
        require(not sequencer.getNextEventTick(&tick), "an empty file has no event");
    }
}
