/*
 *  Copyright (C) Alexis Archambault
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License version 2 as
 *  published by the Free Software Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 */

#ifdef __WIN32__

#include "MidiFile.h"
#include "AriaCore.h"
#include "Dialogs/WaitWindow.h"
#include "IO/IOUtils.h"
#include "Midi/Players/MidiFileSequencer.h"
#include "Midi/Players/RtMidiOutput.h"
#include "Midi/Players/Sequencer.h"
#include "Midi/Players/PlatformMidiManager.h"
#include "Midi/CommonMidiUtils.h"
#include "Midi/Sequence.h"
#include "PreferencesData.h"

#include <wx/string.h>
#include <wx/utils.h>
#include <wx/process.h>
#include <wx/regex.h>
#include <wx/strconv.h>
#include <wx/timer.h>
#include <wx/intl.h>
#include <wx/log.h>
#include <wx/msgdlg.h>

namespace AriaMaestosa
{
    // FIXME: cheap way to pass parameters to the thread
    int songLengthInTicks = -1;
    bool playing = false;
    int current_tick = -1;
    int g_current_accurate_tick;

    /**
      * @ingroup midi.players
      *
      * Helper thread class for playback on Windows
      */
    class SequencerThread : public wxThread
    {
        smf::MidiFile* m_midi_file;
        MidiFileSequencer* m_file_sequencer;
        int songLengthInTicks;
        bool selectionOnly;
        int m_start_tick;
        Sequence* sequence;
        RtMidiOutput& m_output;
        
    public:
        
        SequencerThread(const bool selectionOnly, Sequence* sequence, RtMidiOutput& output) : m_output(output)
        {
            m_midi_file = NULL;
            m_file_sequencer = NULL;
            SequencerThread::selectionOnly = selectionOnly;
            SequencerThread::sequence = sequence;
        }
        ~SequencerThread()
        {
            if (m_file_sequencer != NULL) delete m_file_sequencer;
            if (m_midi_file != NULL) delete m_midi_file;
        }
        
        void prepareSequencer()
        {
            m_midi_file = new smf::MidiFile();
            songLengthInTicks = -1;
            m_start_tick = 0;
            makeMidiSequence(sequence, *m_midi_file, selectionOnly, &songLengthInTicks,
                             &m_start_tick, true /* for playback */);
            
            m_file_sequencer = new MidiFileSequencer(*m_midi_file);
        }
        
        void go(int* startTick /* out */)
        {
            if (Create() != wxTHREAD_NO_ERROR)
            {
                std::cerr << "error creating thread" << std::endl;
                return;
            }
            SetPriority(85 /* 0 = min, 100 = max */);
            
            prepareSequencer();
            *startTick = m_start_tick;
            
            Run();
        }
        
        ExitCode Entry()
        {
            AriaSequenceTimer timer(sequence);
            timer.run(m_file_sequencer, songLengthInTicks);
            
            m_output.reset();
            playing = false; // last, a new thread may be started from now on
            
            return 0;
        }
    };
    
    
    /**
      * @ingroup midi.players
      *
      * Main interface for playback on Windows. MIDI messages are sent through RtMidi.
      */
    class WinMidiManager : public PlatformMidiManager
    {
        RtMidiOutput m_output;
        
        bool play(Sequence* sequence, /*out*/int* startTick, bool selectionOnly);
    public:
        
        virtual bool playSequence(Sequence* sequence, /*out*/int* startTick)
        {
            return play(sequence, startTick, false);
            /*
             * see 'playSelected' below, it's essentially the same, just
             * replace 'true' with 'false' where it says 'selection only'
             */
        }
        
        virtual bool playSelected(Sequence* sequence, /*out*/int* startTick)
        {
            return play(sequence, startTick, true);
        }
        
        virtual bool isPlaying()
        {
            return playing;
        }
        
        virtual void stop()
        {
            playing = false;
        }
        
        // export to audio file, e.g. .wav
        virtual void exportAudioFile(Sequence* /*sequence*/, wxString /*filepath*/)
        {
        }
        
        virtual const wxString getAudioExtension()
        {
            return wxEmptyString;
            //return wxT(".wav");
        }
        
        virtual const wxString getAudioWildcard()
        {
            return wxEmptyString;
            //return  wxString( _("WAV file")) + wxT("|*.wav");
        }
        
        // get current tick, either from native API or from a variable (current_tick) you keep around and update from the playback thread
        // current_tick is updated by seq_notify_current_tick
        virtual int trackPlaybackProgression()
        {
            if (current_tick == -1)
            {
                m_output.reset();
                return -1;
            }
            
            return current_tick;
        }
        
        virtual int getAccurateTick()
        {
            return g_current_accurate_tick;
        }
        
        wxArrayString m_devices;
        
        virtual wxArrayString getOutputChoices()
        {
            wxArrayString out;
            out.Add( _("Windows Software Synthesizer") );
            for (unsigned int n=0; n<m_devices.size(); n++)
            {
                out.Add(m_devices[n]);
            }
            return out;
        }
        
        // called when app opens
        virtual void initMidiPlayer()
        {
            PreferencesData* prefs = PreferencesData::getInstance();
            wxString driver = prefs->getValue(SETTING_ID_MIDI_OUTPUT);
            m_devices = RtMidiOutput::getPortNames();
            
            int port;
            if (driver == DEFAULT_PORT || driver == _("Windows Software Synthesizer"))
            {
                prefs->setValue(SETTING_ID_MIDI_OUTPUT, _("Windows Software Synthesizer"));
                
                // the first device is the synthesizer that comes with Windows
                port = RtMidiOutput::getDefaultPort(m_devices);
            }
            else
            {
                port = RtMidiOutput::findPort(m_devices, driver);
                
                if (port == -1)
                {
                    // Before RtMidi was used, the saved name ended with the version of the driver, e.g. " v256"
                    wxRegEx version(wxT(" v[0-9]+$"));
                    version.Replace(&driver, wxEmptyString);
                    port = RtMidiOutput::findPort(m_devices, driver);
                    if (port != -1) prefs->setValue(SETTING_ID_MIDI_OUTPUT, m_devices[port]);
                }
                
                if (port == -1)
                {
                    wxMessageBox( wxString(wxT("Cannot locate MIDI output ")) + driver );
                    return;
                }
            }
            
            if (port == -1 or not m_output.open(m_devices[port]))
            {
                wxMessageBox( _("Failed to initialize MIDI out device") );
            }
        }
        
        // called when app closes
        virtual void freeMidiPlayer()
        {
            playing = false; // if playing, the thread will exit by itself
            m_output.close();
        }
        
        // play/stop a single preview note (no sequencing is to be done, only direct output)
        virtual void playNote(int noteNum, int volume, int duration, int channel, int instrument)
        {
            m_output.playNote(noteNum, volume, duration, channel, instrument);
        }
        
        virtual void stopNote()
        {
            m_output.stopNote();
        }
        
        // ----------------------------------------------------------------------
        // functions below will only be called if you use the generic AriaSequenceTimer
        // if you use a native sequencer instead you can leave them empty
        
        // if you're going to use the generic sequencer/timer, implement those to send events to native API
        virtual void seq_note_on(const int note, const int volume, const int channel)
        {
            m_output.noteOn(note, volume, channel);
        }
        
        
        virtual void seq_note_off(const int note, const int channel)
        {
            m_output.noteOff(note, channel);
        }
        
        virtual void seq_prog_change(const int instrument, const int channel)
        {
            m_output.programChange(instrument, channel);
        }
        
        virtual void seq_controlchange(const int controller, const int value, const int channel)
        {
            m_output.controlChange(controller, value, channel);
        }
        
        virtual void seq_pitch_bend(const int value, const int channel)
        {
            m_output.pitchBend(value, channel);
        }
        
        // called repeatedly by the generic sequencer to tell
        // the midi player what is the current progression
        // the sequencer will call this with -1 as argument to indicate it exits.
        virtual void seq_notify_current_tick(const int tick_arg)
        {
            current_tick = tick_arg;
            
            if (tick_arg == -1)
            {
                // song done
                playing = false;
                m_output.reset();
            }
        }
        
        virtual void seq_notify_accurate_current_tick(const int tick)
        {
            g_current_accurate_tick = tick;
        }
        
        // will be called by the generic sequencer to determine whether it should continue
        // return false to stop it.
        virtual bool seq_must_continue()
        {
            return playing;
        }
        
    };
    
    bool WinMidiManager::play(Sequence* sequence, /*out*/int* startTick, bool selectionOnly)
    {
        if (not m_output.isOpen()) return false;
        if (playing) return false; // already playing
        playing = true;
        current_tick = 0;
        g_current_accurate_tick = 0;
        
        // stop any preview note currently playing
        stopNote();
        
        /*
         * Here there are a few ways to go.
         *
         * PATH 1 : Let helper functions generate midi bytes, and feed them
         *          to a native sequencer API that can read midi bytes
         */
        char* data;
        int datalength = -1;
        
        //AAR : replaced makeMidiBytes by allocAsMidiBytes
        //makeMidiBytes(sequence, true /* selection only */, &songLengthInTicks, startTick, &data, &datalength, true);
        allocAsMidiBytes(sequence, selectionOnly, &songLengthInTicks, startTick, &data, &datalength, true);
        
        // add some breath time at the end so that last note is not cut too sharply
        // 'makeMidiBytes' adds some silence at the end so no need to worry about possible problems
        songLengthInTicks += sequence->ticksPerQuarterNote();
        
        /*
         * PATH 2 : Use the generic Aria sequencer, then native functions below
         *          are used and only need to do direct output when called, no native sequencer invovled
         */
        
        SequencerThread* seqthread = new SequencerThread(selectionOnly, sequence, m_output);
        seqthread->go(startTick);
        
        // don't touch the current tick here : it is relative to the start tick, was reset to 0 above,
        // and is now being updated by the sequencer thread
        m_start_tick = *startTick;
        
        return true;
    }
    
    class WinMidiManagerFactory : public PlatformMidiManagerFactory
    {
    public:
        WinMidiManagerFactory() : PlatformMidiManagerFactory(wxT("Windows"))
        {
        }
        virtual ~WinMidiManagerFactory()
        {
        }
        
        virtual PlatformMidiManager* newInstance()
        {
            return new WinMidiManager();
        }
    };
    WinMidiManagerFactory g_windows_midi_manager_factory;
}

#endif
