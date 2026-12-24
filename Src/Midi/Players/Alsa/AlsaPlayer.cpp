/*
 * Copyright (C) 2007-2010 Marianne Gagnon, based on code
 * Copyright (C) 1999-2003 Steve Ratcliffe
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

#ifdef _ALSA

#include "AriaCore.h"
#include "Midi/Players/Alsa/FluidSynthLauncher.h"
#include "Midi/Players/MidiFileSequencer.h"
#include "Midi/Players/RtMidiOutput.h"
#include "Midi/Players/Sequencer.h"
#include "IO/IOUtils.h"

#include "Midi/Players/PlatformMidiManager.h"
#include "Midi/CommonMidiUtils.h"
#include "Midi/Sequence.h"
#include "PreferencesData.h"
#include "GUI/MainFrame.h"
#include "IO/IOUtils.h"
#include "Dialogs/WaitWindow.h"
#include "Midi/MeasureData.h"
#include "Midi/Track.h"
#include "UnitTest.h"
#include "UnitTestUtils.h"

#include <iostream>
#include <pthread.h>
#include <stdio.h>

#include <wx/wx.h>
#include <wx/utils.h>
#include <wx/process.h>
#include <wx/filename.h>
#include <wx/regex.h>

#include "MidiFile.h"
#include "RtMidi.h"

namespace AriaMaestosa
{

bool g_playing = false;

bool must_stop=false;
Sequence* g_sequence;

/**
  * @brief  Find which port to use
  * @param  names   the available ports
  * @param  setting the port saved in the preferences
  * @return the index of the port within 'names', or -1 if not found
  */
int choosePort(const wxArrayString& names, const wxString& setting)
{
    if (setting == DEFAULT_PORT) return RtMidiOutput::getDefaultPort(names);
    
    const int port = RtMidiOutput::findPort(names, setting);
    if (port != -1) return port;
    
    // Before RtMidi was used, the saved name was "<client number>:<port number> <port name>", for instance
    // "128:0 Synth input port (24071:0)" or "14:0 Midi Through Port-0". RtMidi uses "<client name>:<port number>".
    wxRegEx oldFormat(wxT("^[0-9]+:[0-9]+ (.*)$"));
    if (oldFormat.Matches(setting))
    {
        const wxString oldName = oldFormat.GetMatch(setting, 1);
        for (unsigned int n=0; n<names.Count(); n++)
        {
            const wxString client = names[n].BeforeLast(wxT(':'));
            if (oldName.StartsWith(wxT("Synth input")) ? client.StartsWith(wxT("FLUID Synth"))
                                                       : (not client.IsEmpty() and oldName.StartsWith(client)))
            {
                return n;
            }
        }
        return RtMidiOutput::getDefaultPort(names);
    }
    
    return -1;
}

int currentTick;
int g_current_accurate_tick;

class MyPThread
{
    int id;
    pthread_t thread;
  public:
    MyPThread(){}

    void runFunction(void* (*func)(void*) )
    {
        id = pthread_create( &thread, NULL, func, (void*)NULL);
    }
};


namespace threads
{
  MyPThread export_audio;
}

// --- export to audio thread --
enum AudioExportEngine
{
    FLUIDSYNTH = 0,
    TIMIDITY = 1
};

wxString g_export_audio_filepath;
AudioExportEngine g_export_engine;
wxString g_fluisynth_soundfont;

void* export_audio_func( void *ptr )
{
    // the file is exported to midi, and then we tell timidity to make it into wav
    wxString tempMidiFile = g_export_audio_filepath.BeforeLast('/') + wxT("/aria_temp_file.mid");
    
    AriaMaestosa::exportMidiFile(g_sequence, tempMidiFile);
    wxString cmd;
    
    if (g_export_engine == FLUIDSYNTH)
    {
        // fluidsynth -O s32 -T wav -a file --fast-render=test.wav /usr/share/sounds/sf2/FluidR3_GM.sf2 '/home/mmg/Desktop/angelinblack/Angel in black piano.mid'
        cmd = wxT("fluidsynth -O s32 -T wav -a file --fast-render=\"") + g_export_audio_filepath +
              wxT("\" \"") + g_fluisynth_soundfont + wxT("\" \"") + tempMidiFile + wxT("\"");
    }
    else if (g_export_engine == TIMIDITY)
    {
        cmd = wxT("timidity -Ow -o \"") + g_export_audio_filepath + wxT("\" \"") + tempMidiFile + wxT("\" -idt");
    }
    else
    {
        ASSERT(false);
    }
    
    std::cout << "executing " << cmd.mb_str() << std::endl;
    
    FILE * command_output;
    char output[128];
    int amount_read = 1;
    
    std::cout << "-----------------\ntiMidity output\n-----------------\n";
    try
    {
        command_output = popen(cmd.mb_str(), "r");
        if (command_output == NULL) throw;
		
        while(amount_read > 0)
        {
            amount_read = fread(output, 1, 127, command_output);
            if (amount_read <= 0) break;
            else
            {
                output[amount_read] = '\0';
                std::cout << output << std::endl;
            }
        }
    }
    catch(...)
    {
        std::cout << "An error occured while exporting audio file." << std::endl;
        return (void*)NULL;
    }
    
    std::cout << "\n-----------------" << std::endl;
    pclose(command_output);
    
    // send hide progress window event
    MAKE_HIDE_PROGRESSBAR_EVENT(event);
    getMainFrame()->GetEventHandler()->AddPendingEvent(event);
    
    wxRemoveFile(tempMidiFile);
    
    return (void*)NULL;
}



class SequencerThread : public wxThread
{
    smf::MidiFile* m_midi_file;
    MidiFileSequencer* m_file_sequencer;
    int songLengthInTicks;
    bool selectionOnly;
    int m_start_tick;
    RtMidiOutput& m_output;
    
public:
    
    SequencerThread(const bool selectionOnly, RtMidiOutput& output) : m_output(output)
    {
        m_midi_file = NULL;
        m_file_sequencer = NULL;
        SequencerThread::selectionOnly = selectionOnly;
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
        makeMidiSequence(g_sequence, *m_midi_file, selectionOnly, &songLengthInTicks,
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
        AriaSequenceTimer timer(g_sequence);
        timer.run(m_file_sequencer, songLengthInTicks);

        must_stop = true;
        m_output.reset();
        g_playing = false; // last, a new thread may be started from now on

        return 0;
    }
};

#if 0
#pragma mark -
#endif

/**
  * @ingroup midi.players
  *
  * Main interface for playback on Linux. MIDI messages are sent through RtMidi, which uses the ALSA sequencer.
  */
class AlsaMidiManager : public PlatformMidiManager
{
    RtMidiOutput  m_output;
    wxArrayString m_port_names;
    
    bool play(Sequence* sequence, /*out*/int* startTick, const bool selectionOnly)
    {
        if (not m_output.isOpen()) return true;

        if (g_playing)
        {
            std::cout << "cannot play, it's already playing" << std::endl;
            return false; //already playing
        }
        m_output.stopNote();
        must_stop = false;
        g_playing = true;

        g_sequence = sequence;
        currentTick = 0;
        g_current_accurate_tick = 0;

        SequencerThread* seqthread = new SequencerThread(selectionOnly, m_output);
        seqthread->go(startTick);

        // don't touch the current tick here : it is relative to the start tick, was reset to 0 above,
        // and is now being updated by the sequencer thread
        m_start_tick = *startTick;
        
        return true;
    }
    
public:
    // called when app opens
    virtual void initMidiPlayer()
    {
        wxLogVerbose( wxT("AlsaMidiManager::initMidiPlayer (enter)") );
        PreferencesData* prefs = PreferencesData::getInstance();
        
        if (prefs->getBoolValue(SETTING_ID_LAUNCH_FLUIDSYNTH, false)) launchFluidSynthIfNeeded();
        
        m_port_names = RtMidiOutput::getPortNames();
        if (m_port_names.IsEmpty())
        {
            wxMessageBox( _("No midi port found, no sound will be available.") );
            return;
        }
        
        const wxString setting = prefs->getValue(SETTING_ID_MIDI_OUTPUT);
        const int port = choosePort(m_port_names, setting);
        if (port == -1 or not m_output.open(m_port_names[port]))
        {
            wxString errorMsg = _("The selected ALSA device (%s) could not be opened.");
            errorMsg.Replace(wxT("%s"), (port == -1 ? setting : m_port_names[port]));
            wxMessageBox( errorMsg );
            return;
        }
        
        // the name may be different from the saved one, and the 'Output' menu looks for the name of the port in use
        prefs->setValue(SETTING_ID_MIDI_OUTPUT, m_port_names[port]);
        
        wxLogVerbose( wxT("AlsaMidiManager::initMidiPlayer (exit)") );
    }

    // called when app closes
    virtual void freeMidiPlayer()
    {
        wxLogVerbose( wxT("AlsaMidiManager::freeMidiPlayer") );
        
        must_stop = true; // if playing, the thread will exit by itself
        m_output.close();
    }

    virtual bool playSequence(Sequence* sequence, /*out*/int* startTick)
    {
        return play(sequence, startTick, false /* selection only */);
    }

    virtual bool playSelected(Sequence* sequence, /*out*/int* startTick)
    {
        return play(sequence, startTick, true /* selection only */);
    }

    // returns current midi tick, or -1 if over
    virtual int trackPlaybackProgression()
    {
        return currentTick;
    }

    virtual int getAccurateTick()
    {
        return g_current_accurate_tick;
    }
    
    virtual bool seq_must_continue()
    {
        return not must_stop;
    }

    virtual void seq_notify_current_tick(const int tick)
    {
        currentTick = tick;
    }

    virtual void seq_notify_accurate_current_tick(const int tick)
    {
        g_current_accurate_tick = tick;
    }
    
    virtual bool isPlaying()
    {
        return g_playing;
    }

    virtual void stop()
    {
        must_stop = true;
    }

    virtual const wxString getAudioExtension()
    {
        return wxT(".wav");
    }

    virtual const wxString getAudioWildcard()
    {
        return  wxString( _("WAV file")) + wxT("|*.wav");
    }

    virtual wxArrayString getOutputChoices()
    {
        return m_port_names;
    }
    
    class AudioExportDialog : public wxDialog
    {
        wxRadioBox* m_radioBox;
        wxTextCtrl* m_soundfontTextCtrl;
        wxButton*   m_browseButton;
        
    public:
        AudioExportDialog(wxWindow* parent) : wxDialog(parent, wxID_ANY, _("Settings"), wxDefaultPosition, 
                                                       wxSize(460, 200), wxDEFAULT_DIALOG_STYLE|wxRESIZE_BORDER|wxCLOSE_BOX)
        {
            PreferencesData* prefs = PreferencesData::getInstance();
            g_export_engine = (AudioExportEngine)prefs->getIntValue(SETTING_ID_AUDIO_EXPORT_ENGINE);
            g_fluisynth_soundfont = prefs->getValue(SETTING_ID_FLUIDSYNTH_SOUNDFONT_PATH);
            
            wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
            
            wxStaticText* label = new wxStaticText(this, wxID_ANY, _("Choose the MIDI engine to use to render the file"));
            sizer->Add(label, 0, wxALL, 5);
            
            wxArrayString choices;
            choices.Add(wxT("FluidSynth"));
            choices.Add(wxT("TiMidity"));
            m_radioBox = new wxRadioBox(this, wxID_ANY, _("MIDI Engine"), wxDefaultPosition,
                                                  wxDefaultSize, choices, wxRA_SPECIFY_ROWS);
            m_radioBox->SetSelection(g_export_engine);
            sizer->AddStretchSpacer();
            sizer->Add(m_radioBox, 0, wxEXPAND | wxALL, 5);
            sizer->AddStretchSpacer();
            
            wxStaticText* soundfontLbl = new wxStaticText(this, wxID_ANY, _("Fluidsynth Soundfont"));
            sizer->Add(soundfontLbl, 0, wxALL, 5);
            
            wxBoxSizer* soundFontSizer = new wxBoxSizer(wxHORIZONTAL);
            
            m_soundfontTextCtrl = new wxTextCtrl(this, wxID_ANY, g_fluisynth_soundfont);
            soundFontSizer->Add(m_soundfontTextCtrl, 1, wxALL, 2);
            
            m_browseButton = new wxButton(this, wxID_ANY, wxT("..."), wxDefaultPosition,
                                          wxDLG_UNIT(this,wxSize(15,13)));
            soundFontSizer->Add(m_browseButton, 0, wxALL, 2);
            
            sizer->Add(soundFontSizer, 0, wxALL|wxEXPAND, 5);
        
            sizer->AddStretchSpacer();
            
            m_soundfontTextCtrl->Enable(g_export_engine == FLUIDSYNTH);
            
            wxButton* okBtn = new wxButton(this, wxID_OK, _("OK"));
            wxButton* cancelBtn = new wxButton(this, wxID_CANCEL, _("Cancel"));

            wxStdDialogButtonSizer* stdDialogButtonSizer = new wxStdDialogButtonSizer();
            stdDialogButtonSizer->AddButton(okBtn);
            stdDialogButtonSizer->AddButton(cancelBtn);
            stdDialogButtonSizer->Realize();
            sizer->Add(stdDialogButtonSizer, 0, wxALL|wxEXPAND, 5);
            SetSizer(sizer);
            
            m_radioBox->Connect(m_radioBox->GetId(), wxEVT_COMMAND_RADIOBOX_SELECTED,
                                wxCommandEventHandler(AudioExportDialog::onChange), NULL, this);
            
            m_browseButton->Connect(m_browseButton->GetId(), wxEVT_COMMAND_BUTTON_CLICKED,
                                wxCommandEventHandler(AudioExportDialog::onButtonClicked), NULL, this);
        }
        
        ~AudioExportDialog()
        {
            PreferencesData* prefs = PreferencesData::getInstance();
            
            g_fluisynth_soundfont = m_soundfontTextCtrl->GetValue();
 
            prefs->setValue(SETTING_ID_AUDIO_EXPORT_ENGINE, wxString::Format(wxT("%i"), g_export_engine));
            prefs->setValue(SETTING_ID_FLUIDSYNTH_SOUNDFONT_PATH, g_fluisynth_soundfont);
        }
        
        void onChange(wxCommandEvent& evt)
        {
            bool enable;
            
            //printf("-> %i\n", m_radioBox->GetSelection());
            g_export_engine = (AudioExportEngine)m_radioBox->GetSelection();
            enable = (g_export_engine == FLUIDSYNTH);
            m_soundfontTextCtrl->Enable(enable);
            m_browseButton->Enable(enable);
        }
        
        void onButtonClicked(wxCommandEvent& evt)
        {
            wxFileName soundFontFile(m_soundfontTextCtrl->GetValue());

            wxString soundFontFilePath = showFileDialog(this, _("Select file"), soundFontFile.GetPath(),
                                            soundFontFile.GetFullName(), wxString(_("Sound Font"))+wxT(" (*.sf2)|*.sf2"), false /* open */);
            
            if (!soundFontFilePath.IsEmpty())
            {
                m_soundfontTextCtrl->SetValue(soundFontFilePath);
            }
        }
    };
    
    virtual bool audioExportSetup()
    {
        AudioExportDialog dlg( getMainFrame() );
        return dlg.ShowModal() == wxID_OK;
    }
    
    virtual void exportAudioFile(Sequence* sequence, wxString filepath)
    {
        g_sequence = sequence;
        g_export_audio_filepath = filepath;
        
        threads::export_audio.runFunction( &export_audio_func );
    }
    
    virtual void playNote(int noteNum, int volume, int duration, int channel, int instrument)
    {
        if (g_playing) return;

        m_output.playNote(noteNum, volume, duration, channel, instrument);
    }

    virtual void stopNote()
    {
        m_output.stopNote();
    }

    virtual void seq_note_on(const int note, const int volume, const int channel)
    {
        m_output.noteOn(note, volume, channel);
    }


    virtual void seq_note_off(const int note, const int channel)
    {
        m_output.noteOff(note, channel);
    }

    virtual void seq_prog_change(const int instrumentID, const int channel)
    {
        m_output.programChange(instrumentID, channel);
    }

    virtual void seq_controlchange(const int controller, const int value, const int channel)
    {
        m_output.controlChange(controller, value, channel);
    }

    virtual void seq_pitch_bend(const int value, const int channel)
    {
        m_output.pitchBend(value, channel);
    }

};

class AlsaMidiManagerFactory : public PlatformMidiManagerFactory
{
public:
    AlsaMidiManagerFactory() : PlatformMidiManagerFactory(wxT("Linux/ALSA"))
    {
    }
    virtual ~AlsaMidiManagerFactory()
    {
    }
    
    virtual PlatformMidiManager* newInstance()
    {
        return new AlsaMidiManager();
    }
};
AlsaMidiManagerFactory g_alsa_midi_manager_factory;


}

// ----------------------------------------------------------------------------------------------------------
// ----------------------------------------------------------------------------------------------------------

// defined in PlatformMidiManager.cpp
extern AriaMaestosa::PlatformMidiManager* g_manager;

namespace TestAlsaPlayer
{
    using namespace AriaMaestosa;

    /**
      * Start playing at measure 55 of a 65 measures song, then return what the player reports as
      * progression right after playback started.
      * Plays to a virtual port created by this test, so nothing is audible.
      * @return false if the ALSA sequencer is not available on this machine
      */
    bool playFromMeasure55(const bool selectionOnly, int* startTick, int* expectedStartTick,
                           int* progression, int* accurateTick)
    {
        // include the process ID, in case tests are run several times simultaneously
        const wxString client = wxString::Format(wxT("Aria unit test player %lu"), wxGetProcessId());
        OwnerPtr<RtMidiIn> input;
        try
        {
            input = new RtMidiIn((const char*)client.utf8_str());
        }
        catch (RtError&)
        {
            return false;
        }
        input->openVirtualPort("in");

        Sequence* seq = new Sequence(NULL, NULL, NULL, NULL, false);
        TestSequenceProvider provider(seq);
        AriaMaestosa::setCurrentSequenceProvider(&provider);

        MeasureData* md = seq->getMeasureData();
        {
            ScopedMeasureTransaction tr(md->startTransaction());
            tr->setMeasureAmount(65);
        }
        md->setFirstMeasure(54);
        *expectedStartTick = md->firstTickInMeasure(54);

        Track* t = new Track(seq);
        {
            OwnerPtr<Sequence::Import> import(seq->startImport());
            t->addNote_import(60, *expectedStartTick, md->firstTickInMeasure(60), 100, -1);
        }
        t->selectNote(0, true, true);
        seq->addTrack(t);

        PreferencesData* prefs = PreferencesData::getInstance();
        const wxString previousOutput = prefs->getValue(SETTING_ID_MIDI_OUTPUT);
        const wxString previousLaunch = prefs->getValue(SETTING_ID_LAUNCH_FLUIDSYNTH);
        prefs->setValue(SETTING_ID_MIDI_OUTPUT, client + wxT(":0"));
        prefs->setValue(SETTING_ID_LAUNCH_FLUIDSYNTH, wxT("false"));

        AlsaMidiManager player;
        PlatformMidiManager* previousManager = g_manager;
        g_manager = &player; // the sequencer sends its events to the current manager
        player.initMidiPlayer();

        *startTick = -1;
        if (selectionOnly) player.playSelected(seq, startTick);
        else               player.playSequence(seq, startTick);

        *progression  = player.trackPlaybackProgression();
        *accurateTick = player.getAccurateTick();

        // wait for the note to be played
        bool notePlayed = false;
        for (int n=0; n<400 and not notePlayed; n++)
        {
            std::vector<unsigned char> message;
            input->getMessage(&message);
            notePlayed = (message.size() == 3 and (message[0] & 0xF0) == 0x90 and message[2] == 100);
            if (message.empty()) wxMilliSleep(5);
        }

        // closing the port must stop playback
        player.freeMidiPlayer();
        bool stopped = false;
        for (int n=0; n<400 and not stopped; n++)
        {
            stopped = not player.isPlaying();
            if (not stopped) wxMilliSleep(5);
        }
        wxMilliSleep(50); // let the thread exit

        g_manager = previousManager;
        prefs->setValue(SETTING_ID_MIDI_OUTPUT, previousOutput);
        prefs->setValue(SETTING_ID_LAUNCH_FLUIDSYNTH, previousLaunch);

        require(notePlayed, "the note is sent to the selected port");
        require(stopped, "closing the port stops playback");
        delete seq;
        return true;
    }

    void checkProgressionIsRelative(const bool selectionOnly)
    {
        int startTick, expectedStartTick, progression, accurateTick;
        if (not playFromMeasure55(selectionOnly, &startTick, &expectedStartTick, &progression, &accurateTick))
        {
            std::cout << "(ALSA sequencer not available, skipped) ";
            return;
        }

        require_e(startTick, ==, expectedStartTick, "playback starts at the selected measure");

        // The GUI and the recording code add the start tick to these, so they must not include it already
        require_e(progression,  <, expectedStartTick, "progression is relative to the start tick");
        require_e(accurateTick, <, expectedStartTick, "accurate tick is relative to the start tick");
    }

    UNIT_TEST( TestChoosePort )
    {
        wxArrayString names;
        names.Add(wxT("Midi Through:0"));
        names.Add(wxT("Piano:0"));
        names.Add(wxT("FLUID Synth (1234):0"));

        require_e(choosePort(names, DEFAULT_PORT), ==, 1, "default port");
        require_e(choosePort(names, wxT("FLUID Synth (55):0")), ==, 2, "FluidSynth was restarted");
        require_e(choosePort(names, wxT("Organ:0")), ==, -1, "disconnected device");

        // names saved by previous versions of Aria
        require_e(choosePort(names, wxT("128:0 Synth input port (24071:0)")), ==, 2, "old name of FluidSynth");
        require_e(choosePort(names, wxT("14:0 Midi Through Port-0")), ==, 0, "old name of another port");
        require_e(choosePort(names, wxT("20:0 Organ MIDI 1")), ==, 1, "old name of a disconnected device");
    }

    UNIT_TEST( TestPlaySequenceProgression )
    {
        checkProgressionIsRelative(false);
    }

    UNIT_TEST( TestPlaySelectedProgression )
    {
        checkProgressionIsRelative(true);
    }
}

#endif
