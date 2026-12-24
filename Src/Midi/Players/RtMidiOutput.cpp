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

#include "Midi/Players/RtMidiOutput.h"
#include "UnitTest.h"

#include <iostream>

#include <wx/regex.h>
#include <wx/timer.h>
#include <wx/utils.h>

#include "RtMidi.h"

using namespace AriaMaestosa;

// ----------------------------------------------------------------------------------------------------------

namespace AriaMaestosa
{
    /** Stops the preview note after some time */
    class PreviewNoteTimer : public wxTimer
    {
        RtMidiOutput* m_output;
    public:
        PreviewNoteTimer(RtMidiOutput* output) : wxTimer() { m_output = output; }
        virtual void Notify() { m_output->stopNote(); }
    };
}

namespace
{
    /** @throw RtError */
    wxArrayString listPorts(RtMidiOut& rtmidi)
    {
        wxArrayString out;
        const unsigned int count = rtmidi.getPortCount();
        for (unsigned int n=0; n<count; n++)
        {
            const std::string portName = rtmidi.getPortName(n);
            wxString base(portName.c_str(), wxConvUTF8);
            if (base.IsEmpty()) base = wxString::From8BitData(portName.c_str());
            
            // ports are selected by name, so make sure that two identical devices can be told apart
            wxString name = base;
            for (int i=2; out.Index(name) != wxNOT_FOUND; i++)
            {
                name = base + wxString::Format(wxT(" #%i"), i);
            }
            out.Add(name);
        }
        return out;
    }
    
    unsigned char toDataByte(const int value)
    {
        return (value < 0 ? 0 : (value > 127 ? 127 : value));
    }
}

// ----------------------------------------------------------------------------------------------------------

RtMidiOutput::RtMidiOutput()
{
    m_port            = NULL;
    m_preview_timer   = NULL;
    m_preview_note    = -1;
    m_preview_channel = 0;
}

// ----------------------------------------------------------------------------------------------------------

RtMidiOutput::~RtMidiOutput()
{
    close();
}

// ----------------------------------------------------------------------------------------------------------

wxArrayString RtMidiOutput::getPortNames()
{
    try
    {
        RtMidiOut rtmidi("Aria");
        return listPorts(rtmidi);
    }
    catch (RtError& e)
    {
        std::cerr << "[RtMidiOutput] cannot list MIDI ports: " << e.what() << std::endl;
        return wxArrayString();
    }
}

// ----------------------------------------------------------------------------------------------------------

int RtMidiOutput::findPort(const wxArrayString& names, const wxString& wanted)
{
    const int exactMatch = names.Index(wanted);
    if (exactMatch != wxNOT_FOUND) return exactMatch;
    
    wxRegEx number(wxT("\\([0-9]+\\)"));
    wxString simplifiedWanted = wanted;
    number.ReplaceAll(&simplifiedWanted, wxT("()"));
    
    for (unsigned int n=0; n<names.Count(); n++)
    {
        wxString simplified = names[n];
        number.ReplaceAll(&simplified, wxT("()"));
        if (simplified == simplifiedWanted) return n;
    }
    return -1;
}

// ----------------------------------------------------------------------------------------------------------

int RtMidiOutput::getDefaultPort(const wxArrayString& names)
{
    // "Midi Through" ports make no sound by themselves, so only use one if there is nothing else
    for (unsigned int n=0; n<names.Count(); n++)
    {
        if (not names[n].Lower().Contains(wxT("through"))) return n;
    }
    return (names.IsEmpty() ? -1 : 0);
}

// ----------------------------------------------------------------------------------------------------------

bool RtMidiOutput::open(const wxString& name)
{
    close();
    
    RtMidiOut* port = NULL;
    try
    {
        port = new RtMidiOut("Aria");
        const int id = listPorts(*port).Index(name);
        if (id == wxNOT_FOUND)
        {
            delete port;
            return false;
        }
        port->openPort(id, "Aria Port 0");
    }
    catch (RtError& e)
    {
        std::cerr << "[RtMidiOutput] cannot open MIDI port: " << e.what() << std::endl;
        delete port;
        return false;
    }
    
    m_preview_timer = new PreviewNoteTimer(this);
    
    wxMutexLocker lock(m_lock);
    m_port = port;
    return true;
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::close()
{
    stopNote();
    
    delete m_preview_timer;
    m_preview_timer = NULL;
    
    wxMutexLocker lock(m_lock);
    delete m_port;
    m_port = NULL;
}

// ----------------------------------------------------------------------------------------------------------

bool RtMidiOutput::isOpen()
{
    wxMutexLocker lock(m_lock);
    return m_port != NULL;
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::send(const int status, const int channel, const int data1, const int data2)
{
    // The playback thread, the recording thread (when playing through) and the main thread may all send messages,
    // and RtMidi is not thread-safe
    wxMutexLocker lock(m_lock);
    if (m_port == NULL) return;
    
    m_message.clear();
    m_message.push_back(status | (channel & 0x0F));
    m_message.push_back(toDataByte(data1));
    if (data2 != -1) m_message.push_back(toDataByte(data2));
    
    try
    {
        m_port->sendMessage(&m_message);
    }
    catch (RtError& e)
    {
        std::cerr << "[RtMidiOutput] cannot send MIDI message: " << e.what() << std::endl;
    }
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::noteOn(const int note, const int volume, const int channel)
{
    send(0x90, channel, note, toDataByte(volume));
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::noteOff(const int note, const int channel)
{
    send(0x80, channel, note, 0);
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::programChange(const int instrument, const int channel)
{
    send(0xC0, channel, instrument);
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::controlChange(const int controller, const int value, const int channel)
{
    send(0xB0, channel, controller, toDataByte(value));
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::pitchBend(const int value, const int channel)
{
    int bend = value + 8192;
    if (bend < 0)     bend = 0;
    if (bend > 16383) bend = 16383;
    send(0xE0, channel, bend & 0x7F, bend >> 7);
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::reset()
{
    for (int channel=0; channel<16; channel++)
    {
        controlChange(120 /* all sound off */,     0,   channel);
        controlChange(121 /* reset controllers */, 0,   channel);
        controlChange(7   /* volume */,            127, channel);
        controlChange(10  /* pan */,               64,  channel);
        pitchBend(0, channel);
    }
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::playNote(const int note, const int volume, const int duration, const int channel,
                            const int instrument)
{
    if (m_preview_timer == NULL) return; // no port is open
    
    stopNote();
    programChange(instrument, channel);
    controlChange(7 /* volume */, 127, channel);
    noteOn(note, volume, channel);
    
    m_preview_note    = note;
    m_preview_channel = channel;
    m_preview_timer->Start(duration > 0 ? duration : 1, wxTIMER_ONE_SHOT);
}

// ----------------------------------------------------------------------------------------------------------

void RtMidiOutput::stopNote()
{
    if (m_preview_note == -1) return;
    
    m_preview_timer->Stop();
    noteOff(m_preview_note, m_preview_channel);
    m_preview_note = -1;
}

// ----------------------------------------------------------------------------------------------------------
// ----------------------------------------------------------------------------------------------------------

namespace TestRtMidiOutput
{
    using namespace AriaMaestosa;
    
    UNIT_TEST( TestPortSelection )
    {
        wxArrayString names;
        require_e(RtMidiOutput::getDefaultPort(names), ==, -1, "there is no default port without ports");
        
        names.Add(wxT("Midi Through:0"));
        require_e(RtMidiOutput::getDefaultPort(names), ==, 0, "'through' ports are used if there is nothing else");
        
        names.Add(wxT("Piano:0"));
        names.Add(wxT("FLUID Synth (1234):0"));
        require_e(RtMidiOutput::getDefaultPort(names), ==, 1, "'through' ports are avoided");
        
        require_e(RtMidiOutput::findPort(names, wxT("Piano:0")), ==, 1, "port found by name");
        require_e(RtMidiOutput::findPort(names, wxT("FLUID Synth (99):0")), ==, 2, "process ID is ignored");
        require_e(RtMidiOutput::findPort(names, wxT("FLUID Synth (99):1")), ==, -1, "port number is not ignored");
        require_e(RtMidiOutput::findPort(names, wxT("Organ:0")), ==, -1, "unknown port not found");
    }
    
    UNIT_TEST( TestClosedPort )
    {
        RtMidiOutput output;
        require(not output.open(wxT("There is no such port")), "opening an unknown port fails");
        require(not output.isOpen(), "no port is open");
        
        // must be harmless
        output.playNote(60, 100, 10, 0, 0);
        output.stopNote();
        output.reset();
        output.close();
    }
    
// a virtual port to send to is only available there
#ifdef _ALSA
    void requireMessage(RtMidiIn& input, const int byte1, const int byte2, const int byte3, const char* what)
    {
        std::vector<unsigned char> message;
        for (int n=0; n<200 and message.empty(); n++)
        {
            input.getMessage(&message);
            if (message.empty()) wxMilliSleep(5);
        }
        std::vector<unsigned char> expected;
        expected.push_back(byte1);
        expected.push_back(byte2);
        if (byte3 != -1) expected.push_back(byte3);
        require(message == expected, what);
    }
    
    UNIT_TEST( TestMessages )
    {
        // include the process ID, in case tests are run several times simultaneously
        const wxString client = wxString::Format(wxT("Aria unit test output %lu"), wxGetProcessId());
        OwnerPtr<RtMidiIn> input;
        try
        {
            input = new RtMidiIn((const char*)client.utf8_str());
        }
        catch (RtError&)
        {
            std::cout << "(ALSA sequencer not available, skipped) ";
            return;
        }
        input->openVirtualPort("in");
        
        const wxArrayString names = RtMidiOutput::getPortNames();
        const int id = names.Index(client + wxT(":0"));
        require(id != wxNOT_FOUND, "the port is listed");
        
        RtMidiOutput output;
        require(output.open(names[id]), "the port can be opened");
        require(output.isOpen(), "the port is open");
        
        output.noteOn(60, 100, 3);
        requireMessage(*input, 0x93, 60, 100, "note on");
        output.noteOff(60, 3);
        requireMessage(*input, 0x83, 60, 0, "note off");
        output.programChange(73, 15);
        requireMessage(*input, 0xCF, 73, -1, "program change");
        output.controlChange(10, 200, 0);
        requireMessage(*input, 0xB0, 10, 127, "control change, with its value clamped");
        output.pitchBend(0, 1);
        requireMessage(*input, 0xE1, 0, 64, "centered pitch bend");
        output.pitchBend(-8192, 1);
        requireMessage(*input, 0xE1, 0, 0, "lowest pitch bend");
        output.pitchBend(8192, 1);
        requireMessage(*input, 0xE1, 127, 127, "highest pitch bend, clamped");
        
        output.playNote(64, 90, 60000, 2, 5);
        requireMessage(*input, 0xC2, 5, -1, "preview note sets the instrument");
        requireMessage(*input, 0xB2, 7, 127, "preview note sets the volume");
        requireMessage(*input, 0x92, 64, 90, "preview note is played");
        output.close();
        requireMessage(*input, 0x82, 64, 0, "closing the port stops the preview note");
        require(not output.isOpen(), "the port is closed");
    }
#endif
}
