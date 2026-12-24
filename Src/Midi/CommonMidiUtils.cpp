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

#include "IO/IOUtils.h"
#include "GUI/GraphicalTrack.h"
#include "Dialogs/WaitWindow.h"
#include "Midi/CommonMidiUtils.h"
#include "Midi/MeasureData.h"
#include "Midi/Players/PlatformMidiManager.h"
#include "Midi/Sequence.h"
#include "Midi/Track.h"
#include "UnitTest.h"
#include "ptr_vector.h"

#include "MidiFile.h"

#include <wx/ffile.h>
#include <wx/filename.h>
#include <wx/intl.h>
#include <wx/log.h>
#include <wx/timer.h>
#include <wx/msgdlg.h>

#include <cmath>
#include <iostream>
#include <sstream>
#include <string>


// Private functions
namespace AriaMaestosa
{
    void addTimeSigFromVector(int n, int amount, MeasureData* measureData,
                              smf::MidiFile& tracks, int substract_ticks);
    void addTempoEventFromSequenceVector(int n, int amount, Sequence* sequence,
                                        smf::MidiFile& tracks, int substract_ticks);
    void addTextEventFromSequenceVector(int n, Sequence* sequence,
                                        smf::MidiFile& tracks, int substract_ticks);
}

// ----------------------------------------------------------------------------------------------------------

/**
  * @brief Get the contents of a midi file
  * @return false on failure
  */
static bool writeMidiData(smf::MidiFile& tracks, /*out*/std::string& data)
{
    // midifile would write a corrupt file if events were out of order
    for (int t=0; t<tracks.getNumTracks(); t++)
    {
        for (int n=1; n<tracks[t].size(); n++)
        {
            if (tracks[t][n].tick < tracks[t][n - 1].tick)
            {
                fprintf(stderr, "[writeMidiData] events out of order in track %i : tick %i then %i\n",
                        t, tracks[t][n - 1].tick, tracks[t][n].tick);
                return false;
            }
        }
    }
    
    std::ostringstream stream;
    if (not tracks.write(stream)) return false;
    data = stream.str();
    return true;
}

// ----------------------------------------------------------------------------------------------------------

bool AriaMaestosa::exportMidiFile(Sequence* sequence, wxString filepath)
{
    // when we're saving, we always want song to start at first measure, so temporarly switch
    // firstMeasure to 0, and set it back in the end
    const int firstMeasureValue = sequence->getMeasureData()->getFirstMeasure();
    sequence->getMeasureData()->setFirstMeasure(0);
    
    smf::MidiFile tracks;
    int length = -1, start = -1;
    const bool success = makeMidiSequence(sequence, tracks, false, &length, &start, false);
    
    sequence->getMeasureData()->setFirstMeasure(firstMeasureValue);
    
    std::string data;
    if (not success or not writeMidiData(tracks, data))
    {
        fprintf(stderr, "[exportMidiFile] Error generating midi data\n");
        return false;
    }
    
    // Don't let smf::MidiFile open the file, it does not support unicode paths on Windows
    wxLogNull noLog; // the caller reports errors
    wxFFile file(filepath, wxT("wb"));
    if (not file.IsOpened() or file.Write(data.data(), data.size()) != data.size() or not file.Close())
    {
        fprintf(stderr, "[exportMidiFile] Error writing midi file\n");
        return false;
    }
    
    return true;
}

// ----------------------------------------------------------------------------------------------------------

void AriaMaestosa::addTimeSigFromVector(int n, int amount, MeasureData* measureData,
                                        smf::MidiFile& tracks, int substract_ticks)
{
    int measure = measureData->getTimeSig(n).getMeasure();
    if (measure > measureData->getMeasureAmount())
        return; // event is past the end
    
    int tick = measureData->firstTickInMeasure(measure) - substract_ticks;
    
    if (tick < 0)
    {
        if ((n + 1 < amount and measureData->firstTickInMeasure(measureData->getTimeSig(n+1).getMeasure() ) - substract_ticks > 0) or
            n + 1 == amount)
        {
            // we need to consider event because it's the last and will affect future measures
            tick = 0;
        }
        else
        {
            return; // event does not affect anything in played measures, ignore it
        }
        
    }
    
    tracks.addTimeSignature(0, tick, measureData->getTimeSig(n).getNum(), measureData->getTimeSig(n).getDenom());
}

// ----------------------------------------------------------------------------------------------------------

void AriaMaestosa::addTempoEventFromSequenceVector(int n, int amount, Sequence* sequence,
                                                   smf::MidiFile& tracks, int substract_ticks)
{
    int tempo_time = sequence->getTempoEvent(n)->getTick() - substract_ticks;
    
    if (tempo_time < 0)
    {
        if ( (n+1<amount and sequence->getTempoEvent(n + 1)->getTick() > substract_ticks) or n + 1 == amount)
        {
            tempo_time = 0; // we need to consider event because it's the last and will affect future measures
        }
        else
        {
            return; // event does not affect anything not in played measures, ignore it
        }
        
    }
        
    // use a 1/32 bpm resolution
    const double tempo = convertTempoBendToBPM(sequence->getTempoEvent(n)->getValue());
    tracks.addTempo(0, tempo_time, floor(tempo * 32.0) / 32.0);
}

// ----------------------------------------------------------------------------------------------------------

void AriaMaestosa::addTextEventFromSequenceVector(int n, Sequence* sequence,
                                                  smf::MidiFile& tracks, int substract_ticks)
{
    const TextEvent* evt = sequence->getTextEvents().getConst(n);
    
    if (evt->getController() != PSEUDO_CONTROLLER_LYRICS)
    {
        fprintf(stderr, "WARNING: Unknown text event type : %i\n", evt->getController());
        return;
    }
    
    tracks.addLyric(0, evt->getTick(), (const char*)evt->getText().getModel()->getValue().ToUTF8());
}

using namespace AriaMaestosa;

class IMergeSource
{
public:
    virtual ~IMergeSource() {}
    virtual bool hasMore() = 0;
    virtual int  getNextTick() = 0;
    virtual void pop() = 0;
};

void merge( ptr_vector<IMergeSource>& sources )
{
    while (true)
    {
        IMergeSource* min = NULL;
        int min_tick = -1;
        for (int n=0; n<sources.size(); n++)
        {
            if (sources[n].hasMore())
            {
                if (min_tick == -1 or sources[n].getNextTick() < min_tick)
                {
                    min_tick = sources[n].getNextTick();
                    ASSERT_E(min_tick, >=, 0);
                    min = sources.get(n);
                }
            }
        }
        
        if (min == NULL)
        {
            // all sources are empty
            return;
        }
        
        min->pop();
    }
}

const int* MergeTestData = (int[]){1,2,4,6,8,12,14,17,19,23}; 
const int* MergeTestData2 = (int[]){5,8,12,15,25,46,48,70,71,72}; 
const int* MergeTestData3 = (int[]){3,3,4,5,6,6,7,8,9,10};

UNIT_TEST( MergeTest )
{
    std::vector<int> output;
    
    class A : public IMergeSource
    {
        int i;
        std::vector<int>& m_output;
    public:
        A(std::vector<int>& poutput) : m_output(poutput) { i = 0; }
        virtual bool hasMore() { return i < 10; }
        virtual int  getNextTick() { return MergeTestData[i]; }
        virtual void pop() { m_output.push_back(MergeTestData[i]); i++; }
    };
    class B : public IMergeSource
    {
        int i;
        std::vector<int>& m_output;
    public:
        B(std::vector<int>& poutput) : m_output(poutput) { i = 0; }
        virtual bool hasMore() { return i < 10; }
        virtual int  getNextTick() { return MergeTestData2[i]; }
        virtual void pop() { m_output.push_back(MergeTestData2[i]); i++; }
    };
    class C : public IMergeSource
    {
        int i;
        std::vector<int>& m_output;
    public:
        C(std::vector<int>& poutput) : m_output(poutput) { i = 0; }
        virtual bool hasMore() { return i < 10; }
        virtual int  getNextTick() { return MergeTestData3[i]; }
        virtual void pop() { m_output.push_back(MergeTestData3[i]); i++; }
    };
    
    ptr_vector<IMergeSource> sources;
    sources.push_back( new A(output) );
    sources.push_back( new B(output) );
    sources.push_back( new C(output) );
    merge( sources );
    
    require( output.size() == 30, "All numbers were merged" );
    int n = 0;
    require( output[n++] == 1, "The right numbers were merged, in the proper order" );
    require( output[n++] == 2, "The right numbers were merged, in the proper order" );
    require( output[n++] == 3, "The right numbers were merged, in the proper order" );
    require( output[n++] == 3, "The right numbers were merged, in the proper order" );
    require( output[n++] == 4, "The right numbers were merged, in the proper order" );
    require( output[n++] == 4, "The right numbers were merged, in the proper order" );
    require( output[n++] == 5, "The right numbers were merged, in the proper order" );
    require( output[n++] == 5, "The right numbers were merged, in the proper order" );
    require( output[n++] == 6, "The right numbers were merged, in the proper order" );
    require( output[n++] == 6, "The right numbers were merged, in the proper order" );
    require( output[n++] == 6, "The right numbers were merged, in the proper order" );
    require( output[n++] == 7, "The right numbers were merged, in the proper order" );
    require( output[n++] == 8, "The right numbers were merged, in the proper order" );
    require( output[n++] == 8, "The right numbers were merged, in the proper order" );
    require( output[n++] == 8, "The right numbers were merged, in the proper order" );
    require( output[n++] == 9, "The right numbers were merged, in the proper order" );
    require( output[n++] == 10, "The right numbers were merged, in the proper order" );
    require( output[n++] == 12, "The right numbers were merged, in the proper order" );
    require( output[n++] == 12, "The right numbers were merged, in the proper order" );
    require( output[n++] == 14, "The right numbers were merged, in the proper order" );
    require( output[n++] == 15, "The right numbers were merged, in the proper order" );
    require( output[n++] == 17, "The right numbers were merged, in the proper order" );
    require( output[n++] == 19, "The right numbers were merged, in the proper order" );
    require( output[n++] == 23, "The right numbers were merged, in the proper order" );
    require( output[n++] == 25, "The right numbers were merged, in the proper order" );
    require( output[n++] == 46, "The right numbers were merged, in the proper order" );
    require( output[n++] == 48, "The right numbers were merged, in the proper order" );
    require( output[n++] == 70, "The right numbers were merged, in the proper order" );
    require( output[n++] == 71, "The right numbers were merged, in the proper order" );
    require( output[n++] == 72, "The right numbers were merged, in the proper order" );
}

// ----------------------------------------------------------------------------------------------------------

bool AriaMaestosa::makeMidiSequence(Sequence* sequence, /*out*/smf::MidiFile& tracks, bool selectionOnly,
                                    /*out*/int* songLengthInTicks, /*out*/int* startTick, bool playing)
{
    int trackLength = -1;
    int channel     = 0;
    
    int substract_ticks;
    const bool addMetronome = (sequence->playWithMetronome() and playing);
    
    // a new smf::MidiFile already contains one track; we use it for tempo, time signatures, etc.
    ASSERT_E(tracks.getNumTracks(), ==, 1);
    tracks.addTracks(sequence->getTrackAmount() + (addMetronome ? 1 : 0));
    tracks.setTicksPerQuarterNote( sequence->ticksPerQuarterNote() );
    
    MeasureData* md = sequence->getMeasureData();
    
    bool tooManyChannelsMessageShown = false;
    
    const int past_end_time = (playing and not sequence->isLoopEnabled() ? sequence->ticksPerQuarterNote()*4 : 0);
    
    if (selectionOnly)
    {
        //  ---- add events to tracks
        trackLength = sequence->getCurrentTrack()->addMidiEvents(tracks,
                                                                 sequence->getCurrentTrackID() + 1,
                                                                 channel,
                                                                 md->getFirstMeasure(),
                                                                 true,
                                                                 *startTick );
        
        substract_ticks = *startTick;
        
        if (trackLength == -1) return false; // nothing to play in track (empty track - play nothing)
        
        if (sequence->isLoopEnabled())
        {
            // when looping, stop at the measure marked as loop end
            *songLengthInTicks = md->lastTickInMeasure(md->getLoopEndMeasure()) - substract_ticks;
        }
        else
        {
            // Add some time at the end for notes to fade out
            *songLengthInTicks = trackLength + sequence->ticksPerQuarterNote()*2;
        }
    }
    else
    {
        // play from beginning
        (*startTick) = -1;
        
        const int trackAmount = sequence->getTrackAmount();
        for (int n=0; n<trackAmount; n++)
        {
            bool drum_track = (sequence->getTrack(n)->isNotationTypeEnabled(DRUM));
            
            int trackFirstNote = -1;
            
            trackLength = sequence->getTrack(n)->addMidiEvents(tracks, n+1, (drum_track ? 9 : channel),
                                                               md->getFirstMeasure(), false,
                                                               trackFirstNote );
            
            if ((trackFirstNote<(*startTick) and trackFirstNote != -1) or (*startTick) == -1)
            {
                (*startTick) = trackFirstNote;
            }
            
            
            if (trackLength == -1) continue; // nothing to play in track (empty track - skip it)
            if (trackLength > *songLengthInTicks) *songLengthInTicks = trackLength;
            
            if (not drum_track)
            {
                if (channel > 15 and sequence->getChannelManagementType() == CHANNEL_AUTO)
                {
                    if (not tooManyChannelsMessageShown)
                    {
                        if (WaitWindow::isShown()) WaitWindow::hide();
                        wxMessageBox(_("WARNING: this song has too many\nchannels, expect unpredictable output"));
                        std::cout << "WARNING: this song has too many channels, expect unpredictable output" << std::endl;
                        tooManyChannelsMessageShown = true;
                    }
                    channel = 0;
                }
                channel++; if (channel==9) channel++;
            }
        }
        
        if (sequence->isLoopEnabled())
        {
            // when looping, stop at the measure marked as loop end
            *songLengthInTicks = md->lastTickInMeasure(md->getLoopEndMeasure()) - *startTick;
        }
        
        substract_ticks = *startTick;
        
    }
    
    
    if (*songLengthInTicks < 1) return false; // nothing to play at all (empty song - play nothing)
    
    // ---- default tempo
    
    tracks.addTempo(0, 0, sequence->getTempo());
    
    // ----- default key signature
    {
        int amount;
        KeyType keyType;
        
        keyType = sequence->getDefaultKeyType();
        amount = 0;
        
        if (keyType==KEY_TYPE_SHARPS)
        {
            amount = sequence->getDefaultKeySymbolAmount();
        }
        else if (keyType==KEY_TYPE_FLATS)
        {
            amount = -sequence->getDefaultKeySymbolAmount();
        }
            
        // TODO : handle mode (major or minor)
        tracks.addKeySignature(0, 0, amount, 0);
    }
    
    if (not playing)
    {
        // ---- copyright and song name
        // copyright
        if (not sequence->getCopyright().IsEmpty())
        {
            tracks.addCopyright(0, 0, (const char*)sequence->getCopyright().ToUTF8());
        }
        
        // song name
        if (not sequence->getInternalName().IsEmpty())
        {
            tracks.addTrackName(0, 0, (const char*)sequence->getInternalName().ToUTF8());
        }
        
    }// end if not playing
    
    
    // ---- time sig and tempo
    // CoreAudio chokes on time sig changes... easy hack, just ignore them when playing back
    // it's also quicker because time sig events are not heard in any way so no reason to waste time adding
    // them when playing
    // FIXME find real problem
    if (not playing)
    {
        class TimeSigSource : public IMergeSource
        {
            int i;
            int m_count;
            MeasureData* m_md;
            smf::MidiFile& m_tracks;
            int m_substract_ticks;
            
        public:
            
            TimeSigSource(MeasureData* pmd, smf::MidiFile& ptracks, int psubstract_ticks) : m_tracks(ptracks)
            {
                i = 0;
                m_count = pmd->getTimeSigAmount();
                m_md = pmd;
                m_substract_ticks = psubstract_ticks;
            }
            
            virtual bool hasMore()
            {
                return i < m_count;
            }
            virtual int getNextTick()
            {
                int tick = m_md->getTimeSig(i).getTickCache();
                ASSERT_E(tick, >=, 0);
                return tick;
            }
            virtual void pop()
            {
                addTimeSigFromVector(i, m_count, m_md, m_tracks, m_substract_ticks);
                i++;
            }
        };
        class TempoEvtSource : public IMergeSource
        {
            int i;
            int m_count;
            Sequence* m_seq;
            smf::MidiFile& m_tracks;
            int m_substract_ticks;
            
        public:
            
            TempoEvtSource(Sequence* seq, smf::MidiFile& ptracks, int psubstract_ticks) : m_tracks(ptracks)
            {
                i = 0;
                m_count = seq->getTempoEventAmount();
                m_seq = seq;
                m_substract_ticks = psubstract_ticks;
            }
            
            virtual bool hasMore()
            {
                return i < m_count;
            }
            virtual int getNextTick()
            {
                int tick = m_seq->getTempoEvent(i)->getTick();
                ASSERT_E(tick, >=, 0);
                return tick;
            }
            virtual void pop()
            {
                addTempoEventFromSequenceVector(i, m_count, m_seq, m_tracks, m_substract_ticks);
                i++;
            }
        };
        class TextEvtSource : public IMergeSource
        {
            int i;
            int m_count;
            Sequence* m_seq;
            smf::MidiFile& m_tracks;
            int m_substract_ticks;
            
        public:
            
            TextEvtSource(Sequence* seq, smf::MidiFile& ptracks, int psubstract_ticks) : m_tracks(ptracks)
            {
                i = 0;
                m_count = seq->getTextEvents().size();
                m_seq = seq;
                m_substract_ticks = psubstract_ticks;
            }
            
            virtual bool hasMore()
            {
                return i < m_count;
            }
            virtual int getNextTick()
            {
                int tick = m_seq->getTextEvents()[i].getTick();
                ASSERT_E(tick, >=, 0);
                return tick;
            }
            virtual void pop()
            {
                addTextEventFromSequenceVector(i, m_seq, m_tracks, m_substract_ticks);
                i++;
            }
        };
        
        {
            ptr_vector<IMergeSource> sources;
            sources.push_back( new TimeSigSource(md, tracks, substract_ticks) );
            sources.push_back( new TempoEvtSource(sequence, tracks, substract_ticks) );
            sources.push_back( new TextEvtSource(sequence, tracks, substract_ticks) );
            merge( sources );
        }
    }
    else
    {
        // add tempo changes straight away, there's nothing else in track 0 so time order is not a problem
        const int amount = sequence->getTempoEventAmount();
        for (int n=0; n<amount; n++)
        {
            addTempoEventFromSequenceVector(n, amount, sequence, tracks, substract_ticks);
        }
    }
    
    
    
    // ---- add dummy event after the actual end to ensure it doesn't stop playing too quickly
    // adds event way after actual stop point, to make sure song the midi player will reach the last actual note before stopping
    // (e.g. i had issues with Quicktime stopping playback too soon and never actually reaching end of song event)
    if (playing)
    {
        *songLengthInTicks += past_end_time;
        
        const int count = sequence->getTrackAmount();
        for (int n=0; n<count; n++)
        {
            tracks.addController(n+1, *songLengthInTicks, 0, 127, 0);
        }
    }
    else
    {
        // If not playing (but exporting to MIDI), add the event at the declared end of the song
        // to account for empty measures at the end
        
        const int tick = md->lastTickInMeasure(md->getMeasureAmount() - 1);
        
        if (tick > *songLengthInTicks + 1) // add +1 because we'll do -1 just below
        {
            const int count = sequence->getTrackAmount();
            for (int n=0; n<count; n++)
            {
                // -1 to not open a new measure when importing back
                tracks.addController(n+1, tick - 1, 0, 127, 0);
            }
        }
        
    }
    
    // ---- Add metronome track if enabled
    if (addMetronome)
    {
        const int beat = sequence->ticksPerQuarterNote();
        
        const int metronomeInstrument = 37; // 31 (stick), 56 (cowbell), 37 (side stick)
        const int metronomeVolume = 127;
        
        const int metronomeTrackId = sequence->getTrackAmount() + 1;
        
        tracks.addTrackName(metronomeTrackId, 0, "Metronome");
        
        // set maximum volume
        tracks.addController(metronomeTrackId, 0, channel, 7, 127);
        
        // make sure we start on a beat
        const int shift = (*startTick % beat);
        
        double timeBetweenMetronomeHits = beat;

        // add the events
        for (double tick = shift; tick <= *songLengthInTicks + past_end_time; tick += timeBetweenMetronomeHits)
        {
            int measure = sequence->getMeasureData()->measureAtTick((int)tick);
            if (sequence->getMeasureData()->getTimeSigDenominator(measure) == 8)
            {
                if (sequence->getMeasureData()->getTimeSigNumerator(measure) % 3 == 0)
                {
                    timeBetweenMetronomeHits = beat*1.5;
                }
                else if (sequence->getMeasureData()->getTimeSigNumerator(measure) % 2 == 1)
                {
                    timeBetweenMetronomeHits = beat/2.0;
                }
            }
            else
            {
                timeBetweenMetronomeHits = beat;
            }
        
            tracks.addNoteOn(metronomeTrackId, (int)tick, 9 /* channel */, metronomeInstrument, metronomeVolume);
            
            //printf("%i vs %i\n", (int)tick, sequence->getMeasureData()->firstTickInMeasure(measure));
            if (sequence->getMeasureData()->firstTickInMeasure(measure) == tick)
            {
                tracks.addNoteOn(metronomeTrackId, (int)tick, 9 /* channel */, 81 /* triangle */, metronomeVolume);
            }
            
        }
    }
     
    return true;
}

// ----------------------------------------------------------------------------------------------------------

void AriaMaestosa::allocAsMidiBytes(Sequence* sequence, bool selectionOnly, /*out*/int* songlength,
                                    /*out*/int* startTick, /*out*/char** midiSongData, /*out*/int* datalength,
                                    bool playing)
{
    *midiSongData = NULL;
    *datalength = 0;
    
    smf::MidiFile tracks;
    std::string data;
    if (not makeMidiSequence(sequence, tracks, selectionOnly, songlength, startTick, playing) or
        not writeMidiData(tracks, data))
    {
        fprintf(stderr, "[allocAsMidiBytes] Error generating midi data\n");
        return;
    }
    
    *midiSongData = (char*)malloc(data.size());
    memcpy(*midiSongData, data.data(), data.size());
    *datalength = data.size();
}

// ----------------------------------------------------------------------------------------------------------

int AriaMaestosa::getTempo32(const smf::MidiMessage& tempoEvent)
{
    const int microseconds = tempoEvent.getTempoMicroseconds();
    ASSERT_E(microseconds, >=, 0); // -1 means this is not a tempo event
    return (int)(0.5 + 32*60*1e6 / (microseconds == 0 ? 1 : microseconds));
}

// ----------------------------------------------------------------------------------------------------------

int AriaMaestosa::getPitchBendValue(const smf::MidiMessage& pitchBendEvent)
{
    ASSERT(pitchBendEvent.isPitchbend());
    return ((pitchBendEvent.getP2() << 7) | pitchBendEvent.getP1()) - 8192;
}

// ----------------------------------------------------------------------------------------------------------

float AriaMaestosa::convertTempoBendToBPM(float val)
{
    return (127.0 - val)*380.0/128.0 + 20.0;
}

// ----------------------------------------------------------------------------------------------------------

float AriaMaestosa::convertBPMToTempoBend(float tempo)
{
    return 127.0 - ((tempo - 20.0)/380.0*128.0);
}

// ----------------------------------------------------------------------------------------------------------

int AriaMaestosa::getTimeAtTick(int tick, const Sequence* seq)
{
    std::vector<float> tempos;
    std::vector<int> duration;
    
    const int tempo_events_amount = seq->getTempoEventAmount();
    //std::cout << "tempo_events_amount = " << tempo_events_amount << std::endl;
    if (tempo_events_amount < 1 or (tempo_events_amount == 1 and seq->getTempoEvent(0)->getTick() == 0) )
    {
        tempos.push_back(seq->getTempo());
        duration.push_back(tick);
    }
    else
    {
        // multiple tempo changes
        
        if (tick > seq->getTempoEvent(0)->getTick())
        {
            // from beginning to first event
            tempos.push_back(seq->getTempo());
            duration.push_back(seq->getTempoEvent(0)->getTick());
            
            //std::cout << "Firstly, " << (seq->tempoEvents[0].getTick()) << " ticks at " << seq->getTempo() << std::endl;
            
            // other events
            int n;
            for (n = 1; n<tempo_events_amount; n++)
            {
                if (seq->getTempoEvent(n)->getTick() > tick)
                {
                    // this tempo event is only partially used, remove what we had calculated and just to the next part
                    tempos.pop_back();
                    duration.pop_back();
                    break;
                }
                else
                {
                    tempos.push_back( convertTempoBendToBPM(seq->getTempoEvent(n-1)->getValue()) );
                    duration.push_back(seq->getTempoEvent(n)->getTick() - seq->getTempoEvent(n-1)->getTick());
                }
                //std::cout << (duration[duration.size()-1]) << " ticks at " << (tempos[tempos.size()-1]) << std::endl;
            }
            
            if (seq->getTempoEvent(n-1)->getTick() <= tick)
            {
                // after last event
                tempos.push_back( convertTempoBendToBPM(seq->getTempoEvent(n-1)->getValue()) );
                duration.push_back( tick - seq->getTempoEvent(n-1)->getTick() );
            }
        }
        else
        {
            // tick is before the first event!
            tempos.push_back(seq->getTempo());
            duration.push_back(tick);
        }
        
        //std::cout << "Finally, " << (duration[duration.size()-1]) << " ticks at " << (tempos[tempos.size()-1]) << std::endl;
    }
    
    
    float song_duration = 0;
    const int amount = tempos.size();
    for (int n=0; n<amount; n++)
    {
        //printf("%i for %i\n", tempos[n], duration[n]);
        
        // std::cout << " -- adding " << (int)round( ((float)duration[n] * 60.0f ) / ((float)seq->ticksPerQuarterNote() * (float)tempos[n])) << std::endl;
        song_duration += ((float)duration[n] * 60.0f ) / ((float)seq->ticksPerQuarterNote() * (float)tempos[n]);
    }
    
    //wxString duration_label = wxString::Format(wxString(_("Song duration :")) + wxT("  %i:%.2i"), (int)(song_duration/60), song_duration%60);
    //songLength->SetLabel(duration_label);
    
    return (int)round(song_duration);
}

