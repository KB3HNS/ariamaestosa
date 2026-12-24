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

#ifdef _MAC_QUICKTIME_COREAUDIO

#include "CoreMIDIOutput.h"
#include <wx/intl.h>
#include <wx/msgdlg.h>

// ------------------------------------------------------------------------------------------------------

CoreMidiOutput::CoreMidiOutput(wxString driver) : OutputBase()
{
    const wxArrayString ports = AriaMaestosa::RtMidiOutput::getPortNames();
    
    int port = AriaMaestosa::RtMidiOutput::findPort(ports, driver);
    if (port == -1)
    {
        wxMessageBox(_("Unknown MIDI port : ") + driver);
        port = AriaMaestosa::RtMidiOutput::getDefaultPort(ports);
    }
    
    if (port != -1 and not m_output.open(ports[port]))
    {
        fprintf(stderr, "Failed to open MIDI port '%s'\n", (const char*)ports[port].utf8_str());
    }
}

// ------------------------------------------------------------------------------------------------------

CoreMidiOutput::~CoreMidiOutput()
{
}

// ------------------------------------------------------------------------------------------------------

void CoreMidiOutput::note_on(const int note, const int volume, const int channel)
{
    m_output.noteOn(note, volume, channel);
}

// ------------------------------------------------------------------------------------------------------

void CoreMidiOutput::note_off(const int note, const int channel)
{
    m_output.noteOff(note, channel);
}

// ------------------------------------------------------------------------------------------------------

void CoreMidiOutput::prog_change(const int instrument, const int channel)
{
    m_output.programChange(instrument, channel);
}

// ------------------------------------------------------------------------------------------------------

void CoreMidiOutput::controlchange(const int controller, const int value, const int channel)
{
    m_output.controlChange(controller, value, channel);
}

// ------------------------------------------------------------------------------------------------------

void CoreMidiOutput::pitch_bend(const int value, const int channel)
{
    // here the value is 0 to 16383
    m_output.pitchBend(value - 8192, channel);
}

// ------------------------------------------------------------------------------------------------------

#endif
