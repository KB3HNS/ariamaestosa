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

#ifndef __RTMIDI_OUTPUT_H__
#define __RTMIDI_OUTPUT_H__

#include "Utils.h"

#include <vector>
#include <wx/arrstr.h>
#include <wx/string.h>
#include <wx/thread.h>

class RtMidiOut;

namespace AriaMaestosa
{
    class PreviewNoteTimer;
    
    /**
      * @ingroup midi.players
      *
      * Sends MIDI messages to an output port of the system, using RtMidi. Messages are sent immediately; deciding
      * when to send them is up to the caller (see AriaSequenceTimer).
      *
      * Must be created, opened, closed and destroyed from the main thread. Messages can be sent from any thread, and
      * are silently ignored while no port is open.
      */
    class RtMidiOutput
    {
        wxMutex                    m_lock;    //!< protects 'm_port' and 'm_message'
        RtMidiOut*                 m_port;    //!< NULL when no port is open
        std::vector<unsigned char> m_message;
        
        PreviewNoteTimer* m_preview_timer;
        int m_preview_note;                   //!< -1 when no preview note is playing
        int m_preview_channel;
        
        void send(const int status, const int channel, const int data1, const int data2 = -1);
        
        RtMidiOutput(const RtMidiOutput&);
        RtMidiOutput& operator=(const RtMidiOutput&);
        
    public:
        LEAK_CHECK();
        
        RtMidiOutput();
        ~RtMidiOutput();
        
        /** @return the names of the available output ports; each name is unique */
        static wxArrayString getPortNames();
        
        /**
          * @brief  Find a port by name, ignoring numbers in parentheses if there is no exact match: these are often
          *         process IDs, which are different each time, e.g. "FLUID Synth (1234):0"
          * @return the index of the port within 'names', or -1 if not found
          */
        static int findPort(const wxArrayString& names, const wxString& wanted);
        
        /**
          * @brief  Get the port to use if the user did not choose any
          * @return the index of the port within 'names', or -1 if there are no ports
          */
        static int getDefaultPort(const wxArrayString& names);
        
        /**
          * @brief  Open a port; the port that was open, if any, is closed
          * @param  name one of the names returned by 'getPortNames'
          * @return whether the port could be opened
          */
        bool open(const wxString& name);
        void close();
        bool isOpen();
        
        void noteOn(const int note, const int volume, const int channel);
        void noteOff(const int note, const int channel);
        void programChange(const int instrument, const int channel);
        void controlChange(const int controller, const int value, const int channel);
        
        /** @param value -8192 to 8191, where 0 means no bend */
        void pitchBend(const int value, const int channel);
        
        /** Silence all channels, and bring their controllers and pitch bend back to default values */
        void reset();
        
        /** Play a single note, that will stop by itself. Call from the main thread only.
          * @param duration in milliseconds */
        void playNote(const int note, const int volume, const int duration, const int channel, const int instrument);
        
        /** Stop the note started by 'playNote', if it is still playing. Call from the main thread only. */
        void stopNote();
    };
}

#endif
