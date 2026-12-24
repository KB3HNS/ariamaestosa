// by y.fujii <y-fujii at mimosa-pudica.net>, public domain

#if defined( USE_JACK )

#include <algorithm>
#include <memory>
#include <exception>
#include <cassert>
#include <stdint.h>
#include <pthread.h>
#include <jack/jack.h>
#include <jack/midiport.h>
#include <wx/wx.h>
#include "MidiFile.h"
#include "Midi/CommonMidiUtils.h"
#include "Midi/Sequence.h"
#include "Midi/Players/MidiFileSequencer.h"
#include "Midi/Players/PlatformMidiManager.h"


struct ScopedLocker
{
	~ScopedLocker()
	{
		pthread_mutex_unlock(m_mutex);
	}

	ScopedLocker(pthread_mutex_t* m): m_mutex(m)
	{
		if(pthread_mutex_lock(m_mutex) != 0)
			throw std::exception();
	}

	private:
		pthread_mutex_t* m_mutex;
};

class PrivateJackMidiPlayer
{
public:
	// note:
	//     0. do not use new, delete, file i/o syscalls, etc. while _mutex is
	//        being locked.
	//     1. be careful of priority inversion because handleJack() is running
	//        on the high priority thread.

	~PrivateJackMidiPlayer()
	{
		jack_client_close(m_jack);
		pthread_cond_destroy(&m_finish);
		pthread_mutex_destroy(&m_mutex);
		delete m_sequencer;
	}

	PrivateJackMidiPlayer(): m_playing(false), m_frame(0), m_sequencer(0)
	{
		pthread_mutexattr_t mattr;
		pthread_mutexattr_init(&mattr);
		pthread_mutexattr_setprotocol(&mattr, PTHREAD_PRIO_INHERIT);
		if(pthread_mutex_init(&m_mutex, &mattr) != 0)
			throw std::exception();
		pthread_mutexattr_destroy(&mattr);
		try
		{
			if(pthread_cond_init(&m_finish, NULL) != 0)
				throw std::exception();
			try
			{
				m_jack = jack_client_open("aria_maestosa", JackNullOption, NULL);
				if(m_jack == 0)
					throw std::exception();
				try
				{
					jack_set_process_callback(m_jack, &handleJack, this);
					m_port = jack_port_register(
						m_jack, "midi_out", JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0
					);
					if(m_port == 0)
						throw std::exception();
					if(jack_activate(m_jack) != 0)
						throw std::exception();
				}
				catch(...)
				{
					jack_client_close(m_jack);
					throw;
				}
			}
			catch(...)
			{
				pthread_cond_destroy(&m_finish);
				throw;
			}
		}
		catch(...)
		{
			pthread_mutex_destroy(&m_mutex);
			throw;
		}
	}

	void play(const smf::MidiFile& tracks, uint64_t frame = 0)
	{
		AriaMaestosa::MidiFileSequencer* tmp = new AriaMaestosa::MidiFileSequencer(tracks);
		{
			ScopedLocker lock(&m_mutex);
			std::swap(tmp, m_sequencer);
			m_frame = frame;
			m_playing = true;
		}
		delete tmp;
	}

	uint64_t stop()
	{
		ScopedLocker lock(&m_mutex);
		m_playing = false;
		return m_frame;
	}

	void wait()
	{
		ScopedLocker lock(&m_mutex);
		if(m_playing)
		{
			pthread_cond_wait(&m_finish, &m_mutex);
		}
	}

	bool isPlaying()
	{
		ScopedLocker lock(&m_mutex);
		return m_playing;
	}

	int getTick()
	{
		ScopedLocker lock(&m_mutex);
		assert(m_sequencer != 0);
		return m_sequencer->getCurrentTick();
	}
	
	private:
		static int handleJack(jack_nframes_t nFrame, void* selfv)
		{
			PrivateJackMidiPlayer* self = reinterpret_cast<PrivateJackMidiPlayer*>(selfv);
			unsigned srate = jack_get_sample_rate(self->m_jack);
			void* buf = jack_port_get_buffer(self->m_port, nFrame);
			jack_midi_clear_buffer(buf);

			ScopedLocker lock(&self->m_mutex);
			if (self->m_playing)
			{
				// [bgn, end)
				double bgn = self->m_frame * (1000.0 / srate);
				double end = (self->m_frame + nFrame) * (1000.0 / srate);

				self->m_sequencer->goToTimeMs(bgn);

				double t;
				while (self->m_sequencer->getNextEventTimeMs(&t) && t < end)
				{
					int trackId;
					const smf::MidiEvent* msg;
					self->m_sequencer->getNextEvent(&trackId, &msg);

					// msg is NULL for beat markers
					if (msg != NULL and not msg->isMeta())
					{
						unsigned l = msg->size();
						assert(l < 4);
						uint8_t* ev = jack_midi_event_reserve(
							buf, int(t * (srate / 1000.0)) - self->m_frame, l
						);
						std::copy(msg->begin(), msg->end(), ev);
					}
				}
				self->m_frame += nFrame;

				if(!self->m_sequencer->getNextEventTimeMs(&t))
				{
					self->m_playing = false;
					pthread_cond_signal(&self->m_finish);
				}
			}

			return 0;
		}

		jack_client_t* m_jack;
		jack_port_t* m_port;
		bool m_playing;
		uint64_t m_frame;
		AriaMaestosa::MidiFileSequencer* m_sequencer;
		pthread_mutex_t m_mutex;
		pthread_cond_t m_finish;
};


namespace AriaMaestosa
{
class JackMidiPlayer : public PlatformMidiManager
{
	std::unique_ptr<PrivateJackMidiPlayer> player;
	std::unique_ptr<smf::MidiFile> tracks;

public:

	virtual void initMidiPlayer()
	{
        printf("Initializing JACK Midi Driver\n");
		player.reset(new PrivateJackMidiPlayer());
	}

	virtual void freeMidiPlayer()
	{
		player.reset();
	}

    virtual wxArrayString getOutputChoices()
    {
        // TODO: list other devices
        wxArrayString out;
        out.Add( _("Jack") );
        return out;
    }
    
	void resetSync()
	{
		smf::MidiFile tracks;
		tracks.setTicksPerQuarterNote(960);
		for (int ch = 0; ch < 16; ++ch)
		{
			tracks.addController(0, 0, ch, 123 /* all notes off */, 0);
		}

		player->play(tracks);
		player->wait(); // finish playing before destroying tracks.
	}

	virtual void playNote(int note, int vel, int dur, int ch, int inst)
	{
		resetSync();

		tracks.reset(new smf::MidiFile());
		tracks->setTicksPerQuarterNote(960);
		tracks->addPatchChange(0, 0, ch, inst);
		tracks->addNoteOn(0, 0, ch, note, vel); // XXX: some midi devices take time to change programs.
		tracks->addNoteOff(0, dur, ch, note, vel);

		player->play(*tracks);
	}

	virtual void stopNote()
	{
		resetSync();
	}

	virtual bool playSequence(Sequence* seq, int* startTick)
	{
		resetSync();

		int len = -1;
		tracks.reset(new smf::MidiFile());
		makeMidiSequence(seq, *tracks, false, &len, startTick, true);
		player->play(*tracks);

        m_start_tick = *startTick;
		return true;
	}

	virtual bool playSelected(Sequence* seq, int* startTick)
	{
		resetSync();

		int len = -1;
		tracks.reset(new smf::MidiFile());
		makeMidiSequence(seq, *tracks, true, &len, startTick, true);
		player->play(*tracks);

        m_start_tick = *startTick;
        
		return true;
	}

	virtual bool isPlaying()
	{
		return player->isPlaying();
	}

	virtual void stop()
	{
		resetSync();
	}

	virtual int trackPlaybackProgression()
	{
		return player->getTick();
	}

    virtual int getAccurateTick()
    {
        return player->getTick();
    }
    
	virtual wxString const getAudioExtension()
	{
		return wxEmptyString;
	}

	virtual wxString const getAudioWildcard()
	{
		return wxEmptyString;
	}

	virtual void exportAudioFile(Sequence*, wxString)
	{
		assert(false);
	}

};

class JackMidiManagerFactory : public PlatformMidiManagerFactory
{
public:
    JackMidiManagerFactory() : PlatformMidiManagerFactory(wxT("Jack"))
    {
    }
    virtual ~JackMidiManagerFactory()
    {
    }
    
    virtual PlatformMidiManager* newInstance()
    {
        return new JackMidiPlayer();
    }
};
JackMidiManagerFactory g_jack_midi_manager_factory;
}


#endif // defined( USE_JACK )
