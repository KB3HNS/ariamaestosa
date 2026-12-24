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

#include "AriaCore.h"
#include "GUI/GraphicalSequence.h"
#include "IO/MidiFileReader.h"
#include "IO/IOUtils.h"
#include "Midi/CommonMidiUtils.h"
#include "Midi/MeasureData.h"
#include "Midi/Sequence.h"
#include "Midi/Track.h"
#include "PreferencesData.h"
#include "UnitTest.h"
#include "UnitTestUtils.h"

#include "MidiFile.h"

#include <cmath>
#include <sstream>
#include <string>
#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/intl.h>
#include <wx/log.h>

using namespace AriaMaestosa;

// ----------------------------------------------------------------------------------------------------------

/** @brief Read a big-endian number */
static unsigned int readNumber(const std::string& data, const size_t from, const int byteCount)
{
    unsigned int out = 0;
    for (int n=0; n<byteCount; n++) out = (out << 8) | (unsigned char)data[from + n];
    return out;
}

// ----------------------------------------------------------------------------------------------------------

/**
  * @brief Parse the contents of a midi file
  *
  * smf::MidiFile::read is strict and gives up on many slightly incorrect files that can be found in the wild
  * (it also refuses type 2 files). So here we split the file into tracks, and let the midifile library parse
  * each track as if it were a complete file. This way, the following are accepted :
  *  - data before the header (e.g. RIFF/RMID files) and headers that are longer than usual
  *  - type 0 files with many tracks, and type 2 files (all tracks are then considered to be simultaneous)
  *  - unknown chunks between tracks
  *  - tracks that lack an "end of track" event, or that contain garbage after it
  *
  * @param[out] out must be a newly created object
  * @return false if the file could not be parsed
  */
static bool parseMidiData(const std::string& data, /*out*/smf::MidiFile& out)
{
    const size_t header = data.find("MThd");
    if (header == std::string::npos or data.size() - header < 14)
    {
        std::cerr << "[MidiFileReader] ERROR: no midi header found" << std::endl;
        return false;
    }
    
    const size_t headerLength = readNumber(data, header + 4, 4);
    const int trackAmount     = readNumber(data, header + 10, 2);
    const std::string timeDivision = data.substr(header + 12, 2);
    
    if (headerLength < 6 or headerLength > data.size() - header - 8 or
        trackAmount < 1 or readNumber(timeDivision, 0, 2) == 0)
    {
        std::cerr << "[MidiFileReader] ERROR: invalid midi header" << std::endl;
        return false;
    }
    
    size_t pos = header + 8 + headerLength;
    int trackID = 0;
    while (trackID < trackAmount)
    {
        if (data.size() - pos < 8)
        {
            std::cerr << "[MidiFileReader] ERROR: file ends before track " << trackID << std::endl;
            return false;
        }
        
        const std::string chunkType = data.substr(pos, 4);
        const size_t chunkLength = readNumber(data, pos + 4, 4);
        pos += 8;
        
        if (chunkLength > data.size() - pos)
        {
            std::cerr << "[MidiFileReader] ERROR: file ends within track " << trackID << std::endl;
            return false;
        }
        
        if (chunkType == "MTrk")
        {
            if (trackID > 0) out.addTrack(); // a new smf::MidiFile already contains one track
            
            if (chunkLength > 0)
            {
                // The length of the track is ignored by smf::MidiFile
                std::string file("MThd\0\0\0\6\0\0\0\1", 12);
                file += timeDivision;
                file += std::string("MTrk\0\0\0\0", 8);
                file.append(data, pos, chunkLength);
                // This will be ignored if the track already contains an "end of track" event
                file += std::string("\0\xFF\x2F\0", 4);
                
                std::istringstream stream(file);
                smf::MidiFile track;
                if (not track.readSmf(stream))
                {
                    std::cerr << "[MidiFileReader] ERROR: could not parse track " << trackID << std::endl;
                    return false;
                }
                
                for (int n=0; n<track[0].size(); n++) out.addEvent(trackID, track[0][n]);
                out.setTicksPerQuarterNote(track.getTicksPerQuarterNote());
            }
            trackID++;
        }
        pos += chunkLength;
    }
    
    return true;
}

// ----------------------------------------------------------------------------------------------------------

/**
  * @brief Load a midi file into a sequence
  * @param import must remain alive until the amount of measures of the sequence was adapted to lastEventTick
  * @param[out] lastEventTick last event tick for whole song, to find its duration
  */
static bool importMidiFile(Sequence* sequence, Sequence::Import& import, const wxString& filepath,
                           std::set<wxString>& warnings, /*out*/int& lastEventTick)
{
    lastEventTick = 0;
    
    // Don't let smf::MidiFile open the file, it does not support unicode paths on Windows
    std::string data;
    {
        wxLogNull noLog; // the caller reports errors
        wxFFile file(filepath, wxT("rb"));
        if (file.IsOpened())
        {
            char buffer[4096];
            size_t count;
            while ((count = file.Read(buffer, sizeof(buffer))) > 0) data.append(buffer, count);
        }
    }

    smf::MidiFile midiFile;
    if (not parseMidiData(data, midiFile))
    {
        std::cerr << "[MidiFileReader] ERROR: could not parse midi file" << std::endl;
        return false;
    }

    sequence->setChannelManagementType(CHANNEL_MANUAL);
    
    // Flooding the console can slow down imports a lot so avoid printing the same error message repeatedly
    std::set<int> error_message_choker_note;
    std::set<int> error_message_choker_evt;
    bool lsb_message_printed = false;
    
    {
        ScopedMeasureITransaction tr(sequence->getMeasureData()->startImportTransaction());
        
        const int resolution = midiFile.getTicksPerQuarterNote();
        sequence->setTicksPerQuarterNote(resolution);

        const int drum_note_duration = resolution/32+1;

        bool firstTempoEvent = true;

        const int trackAmount = midiFile.getNumTracks();

        // check for empty tracks
        int real_track_amount = 0;
        for (int trackID=0; trackID<trackAmount; trackID++)
        {
            if (midiFile[trackID].size() > 0) real_track_amount++;
        }

        sequence->prepareEmptyTracksForLoading(real_track_amount /*16*/);
            
         // ----------------------------------- for each track -------------------------------------
        int realTrackID=-1;
        for (int trackID=0; trackID<trackAmount; trackID++)
        {
            const smf::MidiEventList& track = midiFile[trackID];

            // FIXME: to get reasonable performance, I have no choice but to kill the progress indicator,
            // wxYield pauses for way too long??
            // if there is a huge amount of tracks, only call wxYield once in a while because calling
            // it everytime could be very slow
            //if ((trackAmount < 10) or (trackID % (trackAmount/10) == 0))
            //{
            //    WaitWindow::setProgress(
            //                            (int)(
            //                                  log(trackID)*100/log(trackAmount)
            //                                  )
            //                            );
            //    wxYield(); // FIXME - use a thread instead
            //}
            
            // ----------------------------------- for each event -------------------------------------

            wxString trackName =  wxT("");

            const int eventAmount = track.size();

            int programChanges = 0;
            
            if (eventAmount == 0) continue;
            realTrackID ++;
            Track* ariaTrack = sequence->getTrack(realTrackID);

            int lastEventTick_inTrack = 0;

            int last_channel = -1;

            bool need_reorder = false;

            for (int eventID=0; eventID<eventAmount; eventID++)
            {

                const smf::MidiEvent& event = track[eventID];

                const int tick = event.tick;

                if (tick < lastEventTick_inTrack) need_reorder = true;
                else                              lastEventTick_inTrack = tick;

                const int channel = event.getChannelNibble();
                
                // i.e. neither a meta event nor a system message
                const bool isChannelEvent = (event.getCommandNibble() != 0xF0);
                if (channel != last_channel and last_channel != -1)
                {
                    if (event.getCommandNibble() == 0x90)
                    {
                        if (error_message_choker_note.find(channel*100 + last_channel) == error_message_choker_note.end())
                        {
                            error_message_choker_note.insert(channel*100 + last_channel);
                            fprintf(stderr, "[MidiFileReader] WARNING: note from channel %i != previous channel %i\n",
                                    channel, last_channel);
                            warnings.insert( _("This MIDI file has tracks that play on multiple MIDI channels. This is not supported by Aria Maestosa.") );
                        }
                        
                        //ariaTrack->setChannel(channel);
                        //last_channel = channel;
                    }
                    else if (isChannelEvent and
                             not (event.isController() and event.getControllerNumber() >= 123 /* all notes off */))
                    {
                        if (error_message_choker_evt.find(channel*100 + last_channel) == error_message_choker_evt.end())
                        {
                            error_message_choker_evt.insert(channel*100 + last_channel);
                            fprintf(stderr, "[MidiFileReader] WARNING: event from channel %i != previous channel %i\n",
                                    channel, last_channel);
                            warnings.insert( _("This MIDI file has a track that sends events on multiple MIDI channels. This is not supported by Aria Maestosa.") );
                        }
                    }
                }

                if (last_channel == -1 and isChannelEvent)
                {
                    ariaTrack->setChannel(channel); // its first iteration
                    last_channel = channel;
                }

                // ----------------------------------- note on -------------------------------------
                if (event.isNoteOn())
                {

                    const int note = ((channel == 9) ? event.getKeyNumber() : 131 - event.getKeyNumber());
                    const int volume = event.getVelocity();

                    ariaTrack->addNote_import(note,
                                             tick,
                                             tick+drum_note_duration /*temporary end until the corresponding note off event is found*/,
                                             volume);

                    continue;
                }
                // ----------------------------------- note off -------------------------------------
                else if (event.isNoteOff()) // includes note on events with a velocity of 0
                {
                    if (channel == 9) continue; // drum notes have no durations so dont care about this event
                    const int note = (131 - event.getKeyNumber());
                    
                    // a note off event was found, find to which note on event it corresponds
                    // (start iterating from the end, because since events are in order it will probably be found near the end)
                    for (int n=ariaTrack->getNoteAmount()-1; n>-1; n--)
                    {

                        if (ariaTrack->getNotePitchID(n) == note and
                           ariaTrack->getNoteEndInMidiTicks(n)==ariaTrack->getNoteStartInMidiTicks(n)+drum_note_duration )
                        {
                            ariaTrack->setNoteEnd_import( tick, n );

                            ASSERT_E(ariaTrack->getNoteEndInMidiTicks(n), ==, tick);

                            break;
                        }//end if


                        if (n == 0)
                        {
                            warnings.insert( wxString::Format(_("This MIDI file appears to be incorrect; a note at tick %i in channel %i does not appear to have an end"), tick, channel) );
                        }
                    } // next

                    continue;
                }
                // ----------------------------------- control change -------------------------------------
                else if ( event.isController() )
                {
                    const int controllerID = event.getControllerNumber();
                    const int value = 127 - event.getControllerValue();

                    if (controllerID == 0) // MSB for bank select, not supported
                    {
                        continue; // MSB bank change not supported
                    }

                    if (controllerID > 32 and controllerID < 64) // 32 is LSB for bank select
                    {
                        // LSB... not supported by Aria ATM
                        if (not lsb_message_printed)
                        {
                            std::cerr << "[MidiFileReader] WARNING: This MIDI files contains LSB controller data."
                                      << " Aria does not support fine control changes and will discard this info."
                                      << std::endl;
                            lsb_message_printed = true;
                        }
                        continue;
                    }


                    if (controllerID == 3 or controllerID == 9 or controllerID == 14 or controllerID == 15 or
                        (controllerID > 19 and controllerID < 32) or (controllerID >= 85 and controllerID <= 87) or
                        controllerID == 89 or controllerID == 90 or (controllerID >= 102 and controllerID <= 119))
                    {
                        warnings.insert( wxString::Format(_("This MIDI file uses controller #%i, which is not part of the MIDI standard. This information will be discarded."), controllerID) );
                    }
                    else if (controllerID == 6 or
                             controllerID == 79 or
                             controllerID == 88 or
                             (controllerID > 95 and controllerID < 200 and controllerID != 127 /*stereo mode*/))
                    {
                        if (controllerID == 6 or controllerID == 38 or controllerID == 100 or controllerID == 101)
                        {
                            // TODO: add support for registered parameters http://www.midi.org/techspecs/midimessages.php#3
                            warnings.insert( _("This MIDI file uses Registered Parameters, which are currently not supported by Aria Maestosa.") );
                        }
                        else if (controllerID == 98 or controllerID == 99)
                        {
                            warnings.insert( _("This MIDI files uses NRPN (Non-Registered Parameters, i.e. non-standard controllers), which are currently not supported by Aria Maestosa.") );
                        }
                        else if (controllerID >= 120 and controllerID <= 127)
                        {
                            // TODO: 120: all sound off
                            //       121: reset controllers
                            //       122: local control on/off
                            //       123: all notes off
                            //       124: omni mode off (+ all notes off)
                            //       125: omni mode on (+ all notes on)
                            //       126: Mono Mode On
                            //       127: Poly Mode On (stereo)
                            warnings.insert( _("This MIDI files uses Channel Mode Message, which are currently not supported by Aria Maestosa.") );
                        }
                        else
                        {
                            warnings.insert( wxString::Format(_("This MIDI file uses unsupported MIDI controller #%i. Data related to this controller will be discarded."), controllerID) );
                        }
                        continue;
                    }

                    if (controllerID == 32) // 32 is LSB for bank select, map to 0
                        ariaTrack->addControlEvent_import(tick, value, 0);
                    else
                        ariaTrack->addControlEvent_import(tick, value, controllerID);

                    continue;
                }
                // ----------------------------------- pitch bend -------------------------------------
                else if ( event.isPitchbend() )
                {

                    int pitchBendVal = getPitchBendValue(event);
                    float value = ControllerEvent::fromPitchBendValue(pitchBendVal);
                    //int value = (int)round( (pitchBendVal+8064.0)*128.0/16128.0 );
                    
                    if (value > 127) value = 127;
                    if (value < 0)   value = 0;

                    ariaTrack->addControlEvent_import(tick, value, PSEUDO_CONTROLLER_PITCH_BEND);
                    continue;
                }
                // ----------------------------------- program chnage -------------------------------------
                else if ( event.isPatchChange() )
                {
                    const int instrument = event.getP1();

                    programChanges++;
                    if (programChanges > 1)
                    {
                        ariaTrack->addControlEvent_import(tick, event.getP1(), PSEUDO_CONTROLLER_INSTRUMENT_CHANGE);
                    }
                    else
                    {
                        if (channel == 9) 
                        {
                            ariaTrack->setDrumKit(instrument);
                            ariaTrack->setNotationType(DRUM, true);
                            ariaTrack->setNotationType(KEYBOARD, false);
                            ariaTrack->setNotationType(GUITAR, false);
                            ariaTrack->setNotationType(SCORE, false);
                        }
                        else
                        {
                            ariaTrack->setInstrument(instrument);
                        }
                    }

                    continue;
                }
                // ----------------------------------- tempo -------------------------------------
                else if ( event.isTempo() and event.size() >= 6 )
                {

                    const float tempo = getTempo32(event)/32.0f;

                    if (firstTempoEvent)
                    {
                        sequence->setTempo( (int)round(tempo) );
                        firstTempoEvent = false;
                        continue;
                    }
                    else
                    {
                        import.addTempoEvent(
                                              new ControllerEvent(PSEUDO_CONTROLLER_TEMPO,
                                                                  tick,
                                                                  convertBPMToTempoBend(tempo)
                                                                  )
                                              );
                        continue;
                    }
                    // ----------------------------------- time key/sig and beat marker -------------------------------------
                }
                else if ( event.isTimeSignature() and event.size() >= 5 and event[4] <= 7 )
                {
                    tr->addTimeSigChange( tick, event[3], 1 << event[4] /* stored as a power of 2 */ );
                    continue;
                }
                else if ( event.isKeySignature() and event.size() >= 5 )
                {
                    /*
                     This meta event is used to specify the key (number of sharps or flats) and scale (major or minor) of a sequence.
                     A positive value for the key specifies the number of sharps and a negative value specifies the number of flats.
                     A value of 0 for the scale specifies a major key and a value of 1 specifies a minor key.
                     source: http://www.sonicspot.com/guide/midifiles.html
                     */
                    int amount = (signed char)event[3];

                    for (int trackn=0; trackn<real_track_amount; trackn++)
                    {
                        if (amount > 0)
                        {
                            sequence->getTrack(trackn)->setKey(amount, KEY_TYPE_SHARPS);
                            sequence->setDefaultKeySymbolAmount(amount);
                            sequence->setDefaultKeyType(KEY_TYPE_SHARPS);
                        }
                        else if (amount < 0)
                        {
                            sequence->getTrack(trackn)->setKey(-amount, KEY_TYPE_FLATS);
                            sequence->setDefaultKeySymbolAmount(-amount);
                            sequence->setDefaultKeyType(KEY_TYPE_FLATS);
                        } 
                    }
                    // FIXME - does midi allow a different key for each track?

                }
                // ----------------------------------- track name / text events -------------------------------------
                else if ( event.isTrackName() )
                {
                    trackName = fromCString(event.getMetaContent().c_str());
                    continue;
                }
                else if ( event.isCopyright() )
                {
                    sequence->setCopyright( fromCString(event.getMetaContent().c_str()) );
                    continue;
                }
                else if ( event.isLyricText() )
                {
                    const std::string text = event.getMetaContent();
                    
                    if (strlen(text.c_str()) > 0)
                    {
                        wxString s(text.c_str(), wxConvUTF8, text.size());
                        if (s.size() == 0)
                        {
                            fprintf(stderr, "[MidiFileReader] WARNING: error converting lyrics (wrong encoding?)\n");
                        }
                        else
                        {
                            sequence->addTextEvent_import(tick, s, PSEUDO_CONTROLLER_LYRICS);
                        }
                    }
                }
                // Other events are ignored
            }//next event

            //std::cout << "name is " << toCString(trackName) << "  last_channel=" << last_channel << " trackID=" << trackID << std::endl;

            if (last_channel != -1)
            {
                if (trackName.Length() == 0) trackName = _("Untitled");
                ariaTrack->setName(trackName);
            }

            if (trackID == 0)
            {
                sequence->setInternalName( trackName );
            }

            if (ariaTrack->getChannel() == 9)
            {
                ariaTrack->setNotationType(DRUM, true);
            }
            else
            {
                // set default editor
                switch (PreferencesData::getInstance()->getIntValue(SETTING_ID_DEFAULT_EDITOR))
                {
                    case 2:
                        ariaTrack->setNotationType(GUITAR, true);
                        break;
                    case 1:
                        ariaTrack->setNotationType(SCORE, true);
                        break;
                    case 0:
                    default:
                        ariaTrack->setNotationType(KEYBOARD, true);
                        break;
                }
            
            }

            // FIXME: when does it happen?? a MIDI file contains only deltas AFAIK, I don't quite see how you can detect an incorrect order
            if (need_reorder)
            {
                std::cerr << "* midi file is wrong, it will be necessary to reorder midi events" << std::endl;
                ariaTrack->reorderNoteVector();
                ariaTrack->reorderControlVector();
            }
            ariaTrack->reorderNoteOffVector();


            if (lastEventTick_inTrack > lastEventTick) lastEventTick = lastEventTick_inTrack;
            
        }//next track

        // erase empty tracks
        for (int n=0; n<sequence->getTrackAmount(); n++)
        {
            if (sequence->getTrack(n)->getNoteAmount() == 0)
            {
                sequence->deleteTrack(n);
                n=-1; // track order changed, start again
            }
        }

        sequence->sortTextEvents();

        // check if we're in one-track-one-channel mode. by the way, make sure all tracks with the
        // same channel use the same instrument
        const int trackAmount_inAriaSeq = sequence->getTrackAmount();
        bool one_track_one_channel = true;
        for (int n=0; n<trackAmount_inAriaSeq; n++)
        {
            for (int j=0; j<trackAmount_inAriaSeq; j++)
            {
                if (n != j and sequence->getTrack(n)->getChannel() == sequence->getTrack(j)->getChannel())
                {
                    // 2 tracks share the same channel... we're not in "one-track-once-channel" mode
                    one_track_one_channel = false;

                    // check whether the 2 tracks have the same instrument.
                    // if not, use the one that is not 1 (since 1 is default value)
                    if (sequence->getTrack(n)->getChannel() != 9)
                    {
                        if (sequence->getTrack(n)->getInstrument() != sequence->getTrack(j)->getInstrument() and
                            sequence->getTrack(j)->getChannel() != 9)
                        {
                            if (sequence->getTrack(n)->getInstrument() == 1)
                            {
                                sequence->getTrack(n)->setInstrument( sequence->getTrack(j)->getInstrument() );
                            }
                            else if (sequence->getTrack(j)->getInstrument() == 1)
                            {
                                sequence->getTrack(j)->setInstrument( sequence->getTrack(n)->getInstrument() );
                            }
                            else
                            {
                                std::cerr << "multiple program changes are not supported by Aria, sorry." << std::endl;
                                sequence->getTrack(j)->setInstrument( sequence->getTrack(n)->getInstrument() ); // arbitrary
                            }
                        }
                    }
                    else
                    {
                        // same but in case of drum track
                        if (sequence->getTrack(n)->getDrumKit() != sequence->getTrack(j)->getDrumKit() and
                            sequence->getTrack(j)->getChannel() == 9)
                        {
                            // FIXME: what is this "1" below???
                            if (sequence->getTrack(n)->getDrumKit() == 1)
                            {
                                sequence->getTrack(n)->setDrumKit( sequence->getTrack(j)->getDrumKit() );
                            }
                            else if (sequence->getTrack(j)->getDrumKit() == 1)
                            {
                                sequence->getTrack(j)->setDrumKit( sequence->getTrack(n)->getDrumKit() );
                            }
                            else
                            {
                                std::cerr << "multiple program changes (drums) are not supported by Aria, sorry." << std::endl;
                                sequence->getTrack(j)->setDrumKit( sequence->getTrack(n)->getDrumKit() ); // arbitrary
                            }
                        }
                        else
                        {
                            // force updating the label
                            sequence->getTrack(n)->setDrumKit( sequence->getTrack(n)->getDrumKit() );
                        }
                    }
                }
            }//next j
        }//next n

        if (one_track_one_channel) sequence->setChannelManagementType(CHANNEL_AUTO);
    } // end measure data transaction

    return true;
}

/** @brief Set the length of an imported song, given its last event */
static void setSongLength(Sequence* sequence, const int lastEventTick)
{
    MeasureData* md = sequence->getMeasureData();
    int measureAmount_i = md->measureAtTick(lastEventTick);
    
    std::cout << "[loadMidiFile] song length = " << measureAmount_i << " measures, last_event_tick="
              << lastEventTick << ", beat length = " << sequence->ticksPerQuarterNote() << std::endl;

    if (measureAmount_i < 1) measureAmount_i = 1;

    ScopedMeasureTransaction tr(md->startTransaction());
    tr->setMeasureAmount( measureAmount_i );
}

// ----------------------------------------------------------------------------------------------------------

bool AriaMaestosa::loadMidiFile(GraphicalSequence* gseq, wxString filepath, std::set<wxString>& warnings)
{
    Sequence* sequence = gseq->getModel();
    
    OwnerPtr<Sequence::Import> import(sequence->startImport());
    
    int lastEventTick;
    if (not importMidiFile(sequence, *import, filepath, warnings, lastEventTick)) return false;
    
    gseq->setZoom(100);
    setSongLength(sequence, lastEventTick);
    gseq->setZoom(100);

    sequence->clearUndoStack();

    return true;
}

// ----------------------------------------------------------------------------------------------------------

namespace TestMidiFileReader
{
    using namespace AriaMaestosa;
    
    const std::string END_OF_TRACK("\0\xFF\x2F\0", 4);
    
    /** One quarter note (note 60, velocity 100) at tick 0, given 96 ticks per quarter note. Uses running status. */
    const std::string NOTE("\0\x90\x3C\x64\x60\x3C\0", 7);
    
    std::string number(const unsigned int value, const int byteCount)
    {
        std::string out;
        for (int n=byteCount - 1; n>=0; n--) out += (char)((value >> (n*8)) & 0xFF);
        return out;
    }
    std::string chunk(const std::string& type, const std::string& data)
    {
        return type + number(data.size(), 4) + data;
    }
    std::string header(const int type, const int trackAmount)
    {
        return chunk("MThd", number(type, 2) + number(trackAmount, 2) + number(96, 2));
    }
    
    /** Check that data can be parsed, and that its last track contains NOTE */
    void checkParses(const std::string& data, const int expectedTrackAmount)
    {
        smf::MidiFile file;
        require(parseMidiData(data, file), "the file is accepted");
        require_e(file.getNumTracks(), ==, expectedTrackAmount, "all tracks are read");
        require_e(file.getTicksPerQuarterNote(), ==, 96, "the resolution is read");
        
        const smf::MidiEventList& track = file[expectedTrackAmount - 1];
        require_e(track.size(), ==, 3, "all events are read");
        require(track[0].isNoteOn(), "note on is read");
        require_e(track[0].tick, ==, 0, "note on is at the right time");
        require_e(track[0].getKeyNumber(), ==, 60, "note has the right pitch");
        require(track[1].isNoteOff(), "note off is read");
        require_e(track[1].tick, ==, 96, "note off is at the right time");
        require(track[2].isEndOfTrack(), "track is terminated");
    }
    
    bool parses(const std::string& data)
    {
        smf::MidiFile file;
        return parseMidiData(data, file);
    }

    UNIT_TEST( TestParseTolerance )
    {
        const std::string track = chunk("MTrk", NOTE + END_OF_TRACK);
        
        checkParses(header(0, 1) + track, 1);
        checkParses(header(1, 2) + track + track, 2);
        checkParses(header(0, 2) + track + track, 2);
        checkParses(header(2, 2) + track + track, 2);
        checkParses("RIFF....RMIDdata...." + header(1, 1) + track, 1);
        checkParses(chunk("MThd", number(1, 2) + number(1, 2) + number(96, 2) + "xx") + track, 1);
        checkParses(header(1, 2) + track + chunk("XFIH", "abcd") + track, 2);
        checkParses(header(1, 1) + chunk("MTrk", NOTE), 1);
        checkParses(header(1, 2) + chunk("MTrk", NOTE + END_OF_TRACK + "garbage") + track, 2);
        checkParses(header(1, 2) + chunk("MTrk", "") + track, 2);
        checkParses(header(1, 1) + track + "garbage", 1);
    }

    UNIT_TEST( TestParseInvalid )
    {
        const std::string track = chunk("MTrk", NOTE + END_OF_TRACK);
        const std::string file = header(1, 1) + track;
        
        require(not parses(""), "an empty file is refused");
        require(not parses("this is not a midi file"), "random data is refused");
        require(not parses(header(1, 0)), "a file without tracks is refused");
        require(not parses(header(1, 2) + track), "a file with missing tracks is refused");
        for (unsigned int n=0; n<file.size(); n++)
        {
            require(not parses(file.substr(0, n)), "a truncated file is refused");
        }
    }

    /** Export a sequence to a midi file, import it back, and check nothing was lost */
    UNIT_TEST( TestExportThenImport )
    {
        OwnerPtr<Sequence> seq(new Sequence(NULL, NULL, NULL, NULL, false));
        TestSequenceProvider provider(seq);
        AriaMaestosa::setCurrentSequenceProvider(&provider);
        
        const wxString songName  = wxString::FromUTF8("Chanson d'\xC3\xA9t\xC3\xA9");
        const wxString trackName = wxString::FromUTF8("Fl\xC3\xBBte");
        const wxString lyrics    = wxString::FromUTF8("\xE3\x81\x82");
        const int beat = seq->ticksPerQuarterNote();
        
        {
            OwnerPtr<Sequence::Import> import(seq->startImport());
            seq->addTrack();
            seq->setChannelManagementType(CHANNEL_MANUAL);
            seq->setInternalName(songName);
            seq->setCopyright(wxT("(c) me"));
            seq->setTempo(110);
            seq->setDefaultKeySymbolAmount(3);
            seq->setDefaultKeyType(KEY_TYPE_FLATS);
            import->addTempoEvent(new ControllerEvent(PSEUDO_CONTROLLER_TEMPO, beat*2, convertBPMToTempoBend(87)));
            seq->addTextEvent_import(beat, lyrics, PSEUDO_CONTROLLER_LYRICS);
            
            Track* t = seq->getTrack(0);
            t->setName(trackName);
            t->setChannel(4);
            t->setInstrument(73);
            t->addNote_import(71, 0,    beat,   100);
            t->addNote_import(74, beat, beat*3, 64);
            // Make the song much longer than the default amount of measures
            t->addNote_import(75, beat*4*99, beat*4*99 + beat, 64);
            t->addControlEvent_import(beat,   27, 10);
            t->addControlEvent_import(beat*2, ControllerEvent::fromPitchBendValue(-2000), PSEUDO_CONTROLLER_PITCH_BEND);
            t->reorderNoteOffVector();
            setSongLength(seq, beat*4*100);
        }
        
        const wxString path = wxFileName::CreateTempFileName(wxT("aria_utest"));
        const bool exported = exportMidiFile(seq, path);
        
        OwnerPtr<Sequence> copy(new Sequence(NULL, NULL, NULL, NULL, false));
        TestSequenceProvider copyProvider(copy);
        AriaMaestosa::setCurrentSequenceProvider(&copyProvider);
        std::set<wxString> warnings;
        int lastEventTick = -1;
        bool imported;
        {
            OwnerPtr<Sequence::Import> import(copy->startImport());
            imported = importMidiFile(copy, *import, path, warnings, lastEventTick);
            if (imported) setSongLength(copy, lastEventTick);
        }
        wxRemoveFile(path);
        
        require(exported, "export succeeds");
        require(imported, "import succeeds");
        require_e(warnings.size(), ==, 0, "there are no warnings");
        require_e(copy->getMeasureData()->getMeasureAmount(), ==, 100, "song length is kept");
        require_e(copy->ticksPerQuarterNote(), ==, beat, "resolution is kept");
        require_e(copy->getTempo(), ==, 110, "tempo is kept");
        require(copy->getInternalName() == songName, "song name is kept");
        require(copy->getCopyright() == wxT("(c) me"), "copyright is kept");
        require_e(copy->getDefaultKeySymbolAmount(), ==, 3, "key is kept");
        require_e(copy->getDefaultKeyType(), ==, KEY_TYPE_FLATS, "key type is kept");
        require_e(copy->getTempoEventAmount(), ==, 1, "tempo events are kept");
        require_e(copy->getTempoEvent(0)->getTick(), ==, beat*2, "tempo event tick is kept");
        require_e((int)round(convertTempoBendToBPM(copy->getTempoEvent(0)->getValue())), ==, 87, "tempo event is kept");
        require_e(copy->getTextEvents().size(), ==, 1, "lyrics are kept");
        require(copy->getTextEvents()[0].getText().getModel()->getValue() == lyrics, "lyrics are kept");
        
        require_e(copy->getTrackAmount(), ==, 1, "there is one track that contains notes");
        Track* t = copy->getTrack(0);
        require(t->getName() == trackName, "track name is kept");
        require_e(t->getChannel(), ==, 4, "channel is kept");
        require_e(t->getInstrument(), ==, 73, "instrument is kept");
        require_e(t->getNoteAmount(), ==, 3, "notes are kept");
        require_e(t->getNotePitchID(1), ==, 74, "pitch is kept");
        require_e(t->getNoteStartInMidiTicks(1), ==, beat, "note start is kept");
        require_e(t->getNoteEndInMidiTicks(1), ==, beat*3, "note end is kept");
        require_e(t->getNoteVolume(1), ==, 64, "note volume is kept");
        
        const ControllerEvent* pan = t->getControllerEventAt(beat, 10);
        require(pan != NULL, "control changes are kept");
        require_e(pan->getValue(), ==, 27, "control change value is kept");
        
        const ControllerEvent* bend = t->getControllerEventAt(beat*2, PSEUDO_CONTROLLER_PITCH_BEND);
        require(bend != NULL, "pitch bends are kept");
        require(abs(bend->getPitchBendValue() + 2000) <= 1, "pitch bend value is kept");
    }

    UNIT_TEST( TestExportEmptySong )
    {
        OwnerPtr<Sequence> seq(new Sequence(NULL, NULL, NULL, NULL, false));
        TestSequenceProvider provider(seq);
        AriaMaestosa::setCurrentSequenceProvider(&provider);
        seq->addTrack();
        
        const wxString path = wxFileName::CreateTempFileName(wxT("aria_utest"));
        const bool exported = exportMidiFile(seq, path);
        wxRemoveFile(path);
        require(not exported, "there is nothing to export");
        
        char* data = NULL;
        int length = -1, songLength = -1, startTick = -1;
        allocAsMidiBytes(seq, false, &songLength, &startTick, &data, &length, true);
        require(data == NULL, "there is no data");
        require_e(length, ==, 0, "there is no data");
    }
}
