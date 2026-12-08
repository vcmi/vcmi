#include <SDL3/SDL.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3_mixer/SDL_mixer.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace
{
	struct MemorySource
	{
		std::vector<uint8_t> bytes;
		size_t position = 0;
		size_t bytesRead = 0;
		bool closed = false;
	};

	void require(bool condition, const char * message)
	{
		if(!condition)
			throw std::runtime_error(message);
	}

	void writeU16(std::vector<uint8_t> & target, size_t offset, uint16_t value)
	{
		target[offset] = static_cast<uint8_t>(value & 0xFF);
		target[offset + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
	}

	void writeU32(std::vector<uint8_t> & target, size_t offset, uint32_t value)
	{
		for(size_t byte = 0; byte < 4; ++byte)
			target[offset + byte] = static_cast<uint8_t>((value >> (byte * 8)) & 0xFF);
	}

	MemorySource createWave()
	{
		constexpr uint32_t sampleRate = 44100;
		constexpr uint16_t channels = 2;
		constexpr uint16_t bitsPerSample = 16;
		constexpr uint32_t seconds = 10;
		constexpr uint32_t frameBytes = channels * (bitsPerSample / 8);
		constexpr uint32_t dataSize = sampleRate * seconds * frameBytes;

		MemorySource source;
		source.bytes.resize(44 + dataSize);
		auto & bytes = source.bytes;
		bytes[0] = 'R'; bytes[1] = 'I'; bytes[2] = 'F'; bytes[3] = 'F';
		writeU32(bytes, 4, 36 + dataSize);
		bytes[8] = 'W'; bytes[9] = 'A'; bytes[10] = 'V'; bytes[11] = 'E';
		bytes[12] = 'f'; bytes[13] = 'm'; bytes[14] = 't'; bytes[15] = ' ';
		writeU32(bytes, 16, 16);
		writeU16(bytes, 20, 1);
		writeU16(bytes, 22, channels);
		writeU32(bytes, 24, sampleRate);
		writeU32(bytes, 28, sampleRate * frameBytes);
		writeU16(bytes, 32, frameBytes);
		writeU16(bytes, 34, bitsPerSample);
		bytes[36] = 'd'; bytes[37] = 'a'; bytes[38] = 't'; bytes[39] = 'a';
		writeU32(bytes, 40, dataSize);
		return source;
	}

	MemorySource loadMp3Fixture()
	{
		MemorySource source;
		std::ifstream input(VCMI_MUSIC_TEST_MP3, std::ios::binary);
		require(input.good(), "Opening the MP3 seek fixture failed");
		source.bytes.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
		require(!source.bytes.empty(), "The MP3 seek fixture was empty");
		return source;
	}

	Sint64 size(void * userdata)
	{
		return static_cast<Sint64>(static_cast<MemorySource *>(userdata)->bytes.size());
	}

	Sint64 seek(void * userdata, Sint64 offset, SDL_IOWhence whence)
	{
		auto & source = *static_cast<MemorySource *>(userdata);
		Sint64 origin = 0;
		if(whence == SDL_IO_SEEK_CUR)
			origin = static_cast<Sint64>(source.position);
		else if(whence == SDL_IO_SEEK_END)
			origin = static_cast<Sint64>(source.bytes.size());

		const Sint64 next = origin + offset;
		if(next < 0 || static_cast<size_t>(next) > source.bytes.size())
			return -1;
		source.position = static_cast<size_t>(next);
		return next;
	}

	size_t read(void * userdata, void * output, size_t requested, SDL_IOStatus * status)
	{
		auto & source = *static_cast<MemorySource *>(userdata);
		const size_t available = source.bytes.size() - source.position;
		const size_t count = std::min(requested, available);
		std::copy_n(source.bytes.data() + source.position, count, static_cast<uint8_t *>(output));
		source.position += count;
		source.bytesRead += count;
		if(count != requested)
			*status = SDL_IO_STATUS_EOF;
		return count;
	}

	bool close(void * userdata)
	{
		static_cast<MemorySource *>(userdata)->closed = true;
		return true;
	}

	SDL_IOStream * open(MemorySource & source)
	{
		SDL_IOStreamInterface interface;
		SDL_INIT_INTERFACE(&interface);
		interface.size = size;
		interface.seek = seek;
		interface.read = read;
		interface.close = close;
		return SDL_OpenIO(&interface, &source);
	}

	void testDemandReadAndDetach(MIX_Track * track, MIX_Mixer * mixer)
	{
		MemorySource source = createWave();
		const size_t totalBytes = source.bytes.size();
		SDL_IOStream * input = open(source);
		require(input != nullptr, "Opening the seekable test audio stream failed");
		require(MIX_SetTrackIOStream(track, input, true), "Assigning the streamed music input failed");
		require(!source.closed, "The input stream closed before playback");
		require(source.bytesRead < totalBytes / 2, "Stream assignment read the complete audio file");

		require(MIX_PlayTrack(track, 0), "Starting the streamed track failed");
		float samples[441 * 2]{};
		for(int chunk = 0; chunk < 100; ++chunk)
			require(MIX_Generate(mixer, samples, sizeof(samples)) > 0, "Generating streamed audio failed");

		require(source.bytesRead > 0, "Playback did not request any audio data");
		require(source.bytesRead < totalBytes, "Playback consumed the complete ten-second source");
		require(MIX_StopTrack(track, 0), "Stopping the streamed track failed");
		require(!source.closed, "Stopping the track released its still-assigned input unexpectedly");
		require(MIX_SetTrackIOStream(track, nullptr, true), "Detaching the streamed track input failed");
		require(source.closed, "Detaching the track did not release its input stream");
	}

	void testRepeatedReplacement(MIX_Track * track, MIX_Mixer * mixer)
	{
		for(int iteration = 0; iteration < 16; ++iteration)
		{
			MemorySource source = createWave();
			SDL_IOStream * input = open(source);
			require(input != nullptr, "Opening a replacement audio stream failed");
			require(MIX_SetTrackIOStream(track, input, true), "Replacing the streamed track input failed");
			require(MIX_PlayTrack(track, 0), "Starting a replacement streamed track failed");
			float samples[441 * 2]{};
			require(MIX_Generate(mixer, samples, sizeof(samples)) > 0, "Generating replacement audio failed");
			require(MIX_StopTrack(track, 0), "Stopping a replacement streamed track failed");
			require(MIX_SetTrackIOStream(track, nullptr, true), "Detaching a replacement streamed track failed");
			require(source.closed, "A replaced track left its source open");
		}
	}

	void testRejectedInputOwnership(MIX_Track * track)
	{
		MemorySource source;
		source.bytes = {0, 1, 2, 3, 4};
		SDL_IOStream * input = open(source);
		require(input != nullptr, "Opening the invalid test stream failed");
		const bool accepted = MIX_SetTrackIOStream(track, input, true);
		require(!accepted, "The mixer accepted a malformed audio stream");
		require(source.closed, "The mixer did not close the supplied IOStream after input validation");
	}

	void testMp3SeekingAndFade(MIX_Track * track, MIX_Mixer * mixer)
	{
		MemorySource source = loadMp3Fixture();
		SDL_IOStream * input = open(source);
		require(input != nullptr, "Opening the MP3 seek stream failed");
		require(MIX_SetTrackIOStream(track, input, true), "Assigning the MP3 seek stream failed");

		int stoppedCallbacks = 0;
		require(MIX_SetTrackStoppedCallback(track, [](void * userdata, MIX_Track *)
		{
			++*static_cast<int *>(userdata);
		}, &stoppedCallbacks), "Setting the MP3 stop callback failed");

		SDL_PropertiesID options = SDL_CreateProperties();
		require(options != 0, "Creating MP3 playback options failed");
		SDL_SetNumberProperty(options, MIX_PROP_PLAY_START_MILLISECOND_NUMBER, 1500);
		SDL_SetNumberProperty(options, MIX_PROP_PLAY_FADE_IN_MILLISECONDS_NUMBER, 250);
		require(MIX_PlayTrack(track, options), "Starting the seeked MP3 track with a fade failed");
		SDL_DestroyProperties(options);

		const Sint64 remainingFrames = MIX_GetTrackRemaining(track);
		require(remainingFrames > 0 && remainingFrames < 3 * 44100, "The MP3 start position was not applied");

		float samples[441 * 2]{};
		for(int chunk = 0; chunk < 10; ++chunk)
			require(MIX_Generate(mixer, samples, sizeof(samples)) > 0, "Generating seeked MP3 audio failed");

		require(MIX_StopTrack(track, MIX_TrackMSToFrames(track, 100)), "Fading out the seeked MP3 track failed");
		for(int chunk = 0; chunk < 12 && MIX_TrackPlaying(track); ++chunk)
			require(MIX_Generate(mixer, samples, sizeof(samples)) > 0, "Generating the MP3 fade-out failed");

		require(stoppedCallbacks == 1, "The MP3 track did not finish its fade-out");
		require(!source.closed, "The MP3 source closed before the track was detached");
		require(MIX_SetTrackIOStream(track, nullptr, true), "Detaching the MP3 stream failed");
		require(source.closed, "Detaching the MP3 track did not close its source");
		require(MIX_SetTrackStoppedCallback(track, nullptr, nullptr), "Clearing the MP3 stop callback failed");
	}
}

int main()
{
	try
	{
		require(SDL_Init(0), "SDL initialization failed");
		require(MIX_Init(), "SDL_mixer initialization failed");
		SDL_AudioSpec spec{SDL_AUDIO_F32, 2, 44100};
		MIX_Mixer * mixer = MIX_CreateMixer(&spec);
		require(mixer != nullptr, "Creating the CPU-only mixer failed");
		MIX_Track * track = MIX_CreateTrack(mixer);
		require(track != nullptr, "Creating the music track failed");

		testDemandReadAndDetach(track, mixer);
		testRepeatedReplacement(track, mixer);
		testRejectedInputOwnership(track);
		testMp3SeekingAndFade(track, mixer);

		MIX_DestroyMixer(mixer);
		MIX_Quit();
		SDL_Quit();
	}
	catch(const std::exception & error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}

	return 0;
}
