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

#include <wx/thread.h>

#include "GUI/MainFrame.h"
#include "Midi/Players/MidiFileSequencer.h"
#include "Midi/Players/Sequencer.h"
#include "Midi/CommonMidiUtils.h"
#include "Midi/Sequence.h"
#include "Midi/Players/PlatformMidiManager.h"
#include "Midi/Track.h"
#include "UnitTest.h"
#include "UnitTestUtils.h"

#include "MidiFile.h"

// FIXME: the build system should check for them.
#ifdef __WXMSW__
#define HAVE_GETIMEOFDAY 0
#define HAVE_FTIME 1
#else
#define HAVE_GETIMEOFDAY 1
#define HAVE_FTIME 1
#endif

#if HAVE_GETIMEOFDAY
#include <sys/time.h>
#else
#include <sys/timeb.h>
#endif

namespace AriaMaestosa
{

// ------------------------------------------------------------
//     generic portable sequencer/timer implementation
// ------------------------------------------------------------

#if 0
#pragma mark -
#endif

#if HAVE_GETIMEOFDAY

class GetTimeOfDayTimer
{
    timeval _init_time;
public:

    void reset_and_start()
    {
        gettimeofday(&_init_time, 0);
    }
    
    void reset()
    {
        reset_and_start(); // in this timer implementation, both actions are the same
    }    

    int get_elapsed_millis()
    {
        timeval curr_time;
        timeval elap_time;
        gettimeofday(&curr_time, 0);
        timersub(&curr_time, &_init_time, &elap_time);
        return elap_time.tv_sec * 1000 + elap_time.tv_usec / 1000;
    }
};
typedef GetTimeOfDayTimer BasicTimer;

#elif HAVE_FTIME

class FtimeTimer
{
    long initial_sec, initial_millis;
public:
    
    void reset_and_start()
    {
        // FIXME - ftime is apparently obsolete (http://linux.die.net/man/3/ftime)
        // use http://linux.die.net/man/2/gettimeofday instead

        timeb tb;
        ftime(&tb);
        initial_sec = tb.time;
        initial_millis = tb.millitm;
        //std::cout << "time = " << tb.time << " seconds " << tb.millitm << " millis" << std::endl;
    }

    void reset()
    {
        reset_and_start(); // in this timer implementation, both actions are the same
    }
    
    int get_elapsed_millis()
    {
        timeb tb;
        ftime(&tb);

        const long current_sec = tb.time;
        const long current_millis = tb.millitm;

        const long delta_sec = current_sec - initial_sec;

        const long total_millis = delta_sec*1000 - initial_millis + current_millis;
        return total_millis;

    }
};
typedef FtimeTimer BasicTimer;

#else

class DummyTimer
{
    long time;
    public:
    void reset_and_start(){ time=0; }
    int get_elapsed_millis(){ time+=13; return time; }
};
typedef DummyTimer BasicTimer;

#endif

AriaSequenceTimer::AriaSequenceTimer(Sequence* seq)
{
    m_seq = seq;
}

BasicTimer* timer = NULL;

void cleanup_sequencer()
{
    if (timer != NULL) delete timer;
    timer = NULL;
}

int count = 0;

class ReentrencyGuard
{
public:
    
    ReentrencyGuard()
    {
        count++;
    }
    ~ReentrencyGuard()
    {
        count--;
    }
    bool ok()
    {
        return (count == 1);
    }
};

void AriaSequenceTimer::run(MidiFileSequencer* sequencer, const int songLengthInTicks)
{
    // Added because I suspect invalid reentrency is the cause of bug #113
    ReentrencyGuard guard;
    if (not guard.ok())
    {
        fprintf(stderr, "SEVERE INTERNAL ERROR: AriaSequenceTimer::run is not reentrant\n");
        wxBell();
        assert(false);
        return;
    }
    //std::cout << "  * AriaSequenceTimer::run" << std::endl;

    //std::cout << "trying to play " << seq->suggestFileName().mb_str() << std::endl;

    sequencer->goToStart();

    int bpm = m_seq->getTempo();
    const int beatlen = m_seq->ticksPerQuarterNote();

    double ticks_per_millis = (double)bpm * (double)beatlen / (double)60000.0;

    //std::cout << "bpm = " << bpm << " beatlen=" << beatlen << " ticks_per_millis=" << ticks_per_millis << std::endl;

    float next_event_time = 0;

    const smf::MidiEvent* ev = NULL; // remains NULL for beat markers
    int ev_track;

    int tick;
    if (not sequencer->getNextEventTick(&tick))
    {
        std::cerr << "[AriaSequenceTimer] failed to get first event time, returning (did you try to play en empty sequence?)" << std::endl;
        cleanup_sequencer();
        return;
    }
    
    
    long previous_tick = tick;
    
    next_event_time = tick / ticks_per_millis;
    
    timer = new BasicTimer();
    timer->reset_and_start();
    
    long total_millis = 0;
    long last_millis = 0;
    
    int next_metronome_beat = -1;
    int played_metronome_tick = -1;
    
    int next_beat = 0;
    
    while (PlatformMidiManager::get()->seq_must_continue() or PlatformMidiManager::get()->isRecording())
    {
        // process all events that need to be done by the current tick
        while (next_event_time <= total_millis)
        {
            if (not sequencer->getNextEvent( &ev_track, &ev ))
            {
                if (not PlatformMidiManager::get()->isRecording() and not m_seq->isLoopEnabled())
                {
                    std::cerr << "error, failed to retrieve next event, returning" << std::endl;
                    cleanup_sequencer();
                    return;
                }
                else
                {
                    Sequence* sequence = getMainFrame()->getCurrentSequence();
                    if (sequence->playWithMetronome())
                    {
                        // past the end of the song in record mode. Play metronome
                        const int beat = sequence->ticksPerQuarterNote();
                        int metronome_beat = tick - (tick % beat);
                        if (next_metronome_beat == -1 or metronome_beat > next_metronome_beat)
                        {
                            next_metronome_beat = metronome_beat;
                        }
                        
                        const int metronomeInstrument = 37; // 31 (stick), 56 (cowbell), 37 (side stick)
                        const int metronomeVolume = 127;
                        
                        
                        if ((int)tick >= next_metronome_beat and next_metronome_beat != played_metronome_tick)
                        {
                            PlatformMidiManager::get()->seq_note_on(metronomeInstrument, metronomeVolume, 9);
                            played_metronome_tick = next_metronome_beat;
                        }
                    }
                }
            }
            const int channel = (ev == NULL ? 0 : ev->getChannelNibble());

            if (ev == NULL)
            {
                // beat marker, nothing to play
            }
            else if (ev->isNoteOn())
            {
                const int note = ev->getKeyNumber();
                const int volume = ev->getVelocity();
                PlatformMidiManager::get()->seq_note_on(note, volume, channel);
            }
            else if (ev->isNoteOff())
            {
                const int note = ev->getKeyNumber();
                PlatformMidiManager::get()->seq_note_off(note, channel);
            }
            else if (ev->isController())
            {
                const int controllerID = ev->getControllerNumber();
                const int value = ev->getControllerValue();
                PlatformMidiManager::get()->seq_controlchange(controllerID, value, channel);
            }
            else if (ev->isPitchbend())
            {
                const int pitchBendVal = getPitchBendValue(*ev);
                PlatformMidiManager::get()->seq_pitch_bend(pitchBendVal, channel);
            }
            else if (ev->isPatchChange())
            {
                const int instrument = ev->getP1();
                PlatformMidiManager::get()->seq_prog_change(instrument, channel);
            }
            else if (ev->isTempo())
            {
                //std::cout << "tempo event" << std::endl;
                const int event_bpm = getTempo32(*ev)/32;
                ticks_per_millis = (double)event_bpm * (double)beatlen / (double)60000.0;
            }

            previous_tick = tick;

            if (not sequencer->getNextEventTick(&tick))
            {
                // if recording, continue as long as user doesn't press stop.
                // if looping, continue until the loop point, wherever it may be
                if (PlatformMidiManager::get()->isRecording() or m_seq->isLoopEnabled())
                {
                    Sequence* seq = getMainFrame()->getCurrentSequence();
                    tick = previous_tick + seq->ticksPerQuarterNote();
                }
                else
                {
                    cleanup_sequencer();
                    return;
                }
            }
            
            if ((long)tick < (long) previous_tick) continue; // something wrong about time order...
            
            if (previous_tick >= (long)songLengthInTicks)
            {
                // looping when recording makes no sense
                if (m_seq->isLoopEnabled() and not PlatformMidiManager::get()->isRecording())
                {
                    tick = 0;
                    previous_tick = 0;
                    
                    sequencer->goToStart();
                    if (not sequencer->getNextEventTick(&tick))
                    {
                        std::cerr << "[AriaSequenceTimer] failed to get first event time, returning (did you try to play en empty sequence?)" << std::endl;
                        cleanup_sequencer();
                        return;
                    }
                    
                    previous_tick = tick;
                    
                    next_event_time = tick / ticks_per_millis;
                    
                    timer->reset();
                    
                    total_millis = 0;
                    last_millis = 0;
                    
                    next_metronome_beat = -1;
                    played_metronome_tick = -1;
                    
                    next_beat = 0;
                    
                    // all notes off on all channels
                    for (int n = 0; n < 16; n++)
                    {
                        PlatformMidiManager::get()->seq_controlchange(0x7B /* all notes off */, 0, n);
                    }
                }
                else
                {
                    PlatformMidiManager::get()->seq_notify_current_tick(-1);
                    if (not PlatformMidiManager::get()->isRecording())
                    {
                        std::cout << "done, thread will exit" << std::endl;
                        cleanup_sequencer();
                        return;
                    }
                }
            }

            PlatformMidiManager::get()->seq_notify_current_tick(previous_tick);

            //std::cout << "next_event_time was " << next_event_time << " adding " <<
            //((tick - previous_tick) / ticks_per_millis) << " tick=" << tick <<
            //" previous_tick=" << previous_tick << "ticks_per_millis=" << ticks_per_millis << std::endl;
            next_event_time += (tick - previous_tick) / ticks_per_millis;

            /*
            static int i = 0;
            i++; if (i>10) i=0;
            if (i == 1)
            {
                std::cout << "next_event_time = " << next_event_time << "  -> tick = " << tick << std::endl;
            }
            */

        }
        
        wxThread::Sleep(10);
        
        
        last_millis = total_millis;
        assert(timer != NULL);
        const int delta = (timer->get_elapsed_millis() - last_millis);
        
        total_millis += delta;
        
        // FIXME; this will not play well with tempo changes
        PlatformMidiManager::get()->seq_notify_accurate_current_tick(total_millis*ticks_per_millis);
        
        if (PlatformMidiManager::get()->isRecording())
        {
            const int extend_tick = total_millis*ticks_per_millis;
            if (extend_tick >= next_beat)
            {
                wxCommandEvent evt(wxEVT_EXTEND_TICK, wxID_ANY);
                evt.SetInt( extend_tick );
                getMainFrame()->GetEventHandler()->AddPendingEvent( evt );
                
                Sequence* seq = getMainFrame()->getCurrentSequence();
                next_beat += seq->ticksPerQuarterNote();
            }
        }
    }
    
    for (int c=0; c<16; c++)
    {
        PlatformMidiManager::get()->seq_controlchange(123 /* all notes off */, 0, c);
    }
    
    cleanup_sequencer();
}



}

// ----------------------------------------------------------------------------------------------------------

// defined in PlatformMidiManager.cpp
extern AriaMaestosa::PlatformMidiManager* g_manager;

namespace TestSequencer
{
    using namespace AriaMaestosa;
    
    /** Writes down the events it is asked to play */
    class LoggingMidiManager : public PlatformMidiManager
    {
    public:
        std::vector<wxString> m_log;
        int m_last_tick;
        
        LoggingMidiManager() { m_last_tick = 0; }
        
        bool contains(const wxString& what) const
        {
            for (unsigned int n=0; n<m_log.size(); n++)
            {
                if (m_log[n] == what) return true;
            }
            return false;
        }
        
        virtual void seq_note_on(const int note, const int volume, const int channel)
        {
            m_log.push_back(wxString::Format(wxT("on %i %i %i"), note, volume, channel));
        }
        virtual void seq_note_off(const int note, const int channel)
        {
            m_log.push_back(wxString::Format(wxT("off %i %i"), note, channel));
        }
        virtual void seq_prog_change(const int instrument, const int channel)
        {
            m_log.push_back(wxString::Format(wxT("program %i %i"), instrument, channel));
        }
        virtual void seq_controlchange(const int controller, const int value, const int channel)
        {
            m_log.push_back(wxString::Format(wxT("control %i %i %i"), controller, value, channel));
        }
        virtual void seq_pitch_bend(const int value, const int channel)
        {
            m_log.push_back(wxString::Format(wxT("bend %i %i"), value, channel));
        }
        virtual void seq_notify_current_tick(const int tick) { if (tick > m_last_tick) m_last_tick = tick; }
        virtual bool seq_must_continue() { return true; }
        
        virtual bool playSequence(Sequence* sequence, int* startTick) { return false; }
        virtual bool playSelected(Sequence* sequence, int* startTick) { return false; }
        virtual bool isPlaying() { return true; }
        virtual void stop() { }
        virtual void exportAudioFile(Sequence* sequence, wxString filepath) { }
        virtual int trackPlaybackProgression() { return 0; }
        virtual int getAccurateTick() { return 0; }
        virtual void initMidiPlayer() { }
        virtual void freeMidiPlayer() { }
        virtual void playNote(int noteNum, int volume, int duration, int channel, int instrument) { }
        virtual void stopNote() { }
        virtual const wxString getAudioExtension() { return wxEmptyString; }
        virtual const wxString getAudioWildcard() { return wxEmptyString; }
        virtual wxArrayString getOutputChoices() { return wxArrayString(); }
    };
    
    UNIT_TEST( TestPlayback )
    {
        OwnerPtr<Sequence> seq(new Sequence(NULL, NULL, NULL, NULL, false));
        TestSequenceProvider provider(seq);
        AriaMaestosa::setCurrentSequenceProvider(&provider);
        const int beat = seq->ticksPerQuarterNote();
        
        {
            OwnerPtr<Sequence::Import> import(seq->startImport());
            seq->addTrack();
            seq->setChannelManagementType(CHANNEL_MANUAL);
            seq->setTempo(400); // this test plays in real time, so make it short
            
            Track* t = seq->getTrack(0);
            t->setChannel(4);
            t->setInstrument(73);
            t->addNote_import(71, 0, beat, 100);
            t->addControlEvent_import(beat/2, 27, 10);
            t->addControlEvent_import(beat/2, ControllerEvent::fromPitchBendValue(0), PSEUDO_CONTROLLER_PITCH_BEND);
            t->reorderNoteOffVector();
        }
        
        smf::MidiFile file;
        int songLength = -1, startTick = -1;
        require(makeMidiSequence(seq, file, false, &songLength, &startTick, true), "there is something to play");
        MidiFileSequencer sequencer(file);
        
        LoggingMidiManager manager;
        PlatformMidiManager* previousManager = g_manager;
        g_manager = &manager;
        AriaSequenceTimer(seq).run(&sequencer, songLength);
        g_manager = previousManager;
        
        require(manager.contains(wxT("program 73 4")), "the instrument is set");
        require(manager.contains(wxT("on 60 100 4")), "the note is played");
        require(manager.contains(wxT("off 60 4")), "the note is stopped");
        require(manager.contains(wxT("control 10 100 4")), "control changes are played");
        require(manager.contains(wxT("bend 0 4")), "pitch bends are played");
        require_e(manager.m_last_tick, >=, beat*4, "beat markers make playback progress after the last note");
    }
}
