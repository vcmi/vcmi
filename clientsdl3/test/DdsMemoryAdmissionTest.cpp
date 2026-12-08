#include "Global.h"
#include "client/render/hdEdition/DdsFormat.h"
#include "lib/filesystem/CCompressedStream.h"
#include "lib/ScopeGuard.h"
#include <SDL3/SDL.h>
#include <zlib.h>
#include <iostream>

namespace allocationFault
{
thread_local size_t countdown = 0;
thread_local size_t afterDecodedLog = 0;
}

void * operator new(size_t size)
{
	if(allocationFault::countdown && !--allocationFault::countdown)
		throw std::bad_alloc();
	if(auto * result = std::malloc(size ? size : 1))
		return result;
	throw std::bad_alloc();
}
void operator delete(void * pointer) noexcept { std::free(pointer); }
void * operator new[](size_t size) { return ::operator new(size); }
void operator delete[](void * pointer) noexcept { ::operator delete(pointer); }

namespace vstd { CLoggerBase::~CLoggerBase() = default; }
namespace
{
struct SilentLogger final : vstd::CLoggerBase
{
	void log(ELogLevel::ELogLevel, const std::string &) const override {}
	void log(ELogLevel::ELogLevel, const boost::format & format) const override
	{
		if(allocationFault::afterDecodedLog && format.str().find("stage=dds.decode.end") != std::string::npos)
			allocationFault::countdown = std::exchange(allocationFault::afterDecodedLog, 0);
	}
	ELogLevel::ELogLevel getEffectiveLevel() const override { return ELogLevel::INFO; }
	bool isDebugEnabled() const override { return false; }
	bool isTraceEnabled() const override { return false; }
} logger;
SDL_calloc_func savedCalloc = nullptr;
SDL_malloc_func savedMalloc = nullptr;
SDL_realloc_func savedRealloc = nullptr;
bool failNextAllocation = false;
void require(bool value, const char * message) { if(!value) throw std::runtime_error(message); }

std::vector<ui8> sheet(uint32_t width, uint32_t height, bool body = true)
{
	const uint64_t encoded = ((uint64_t(width) + 3) / 4) * ((uint64_t(height) + 3) / 4) * 8;
	std::vector<ui8> data(128 + (body ? encoded : 0));
	auto word = [&](size_t offset, uint32_t value)
	{
		for(int byte = 0; byte < 4; ++byte)
			data[offset + byte] = value >> (8 * byte);
	};
	word(0, FOURCC('D','D','S',' '));
	word(4, 124);
	word(12, height);
	word(16, width);
	word(76, 32);
	word(84, FOURCC('D','X','T','1'));
	return data;
}

struct Bytes final : CInputStream
{
	std::vector<ui8> data;
	si64 position = 0;
	bool rejectBody = false;
	explicit Bytes(std::vector<ui8> data) : data(std::move(data)) {}
	si64 read(ui8 * out, si64 size) override
	{
		if(rejectBody && position + size > 128)
			throw std::runtime_error("DDS body read before admission");
		const auto count = std::min<si64>(size, data.size() - position);
		std::copy_n(data.data() + position, count, out);
		position += count;
		return count;
	}
	si64 seek(si64 target) override { position = std::clamp<si64>(target, 0, data.size()); return position; }
	si64 tell() override { return position; }
	si64 skip(si64 delta) override { const auto before = position; seek(position + delta); return position - before; }
	si64 getSize() override { return data.size(); }
};

template<typename Work> uint64_t deferred(Work work)
{
	try { work(); }
	catch(const MemoryAllocationDeferred & error) { return error.requestedBytes(); }
	throw std::runtime_error("DDS allocation was not deferred");
}

void run()
{
	uint64_t headroom = 1024 * 1024;
	std::function<void()> onProbe;
	MemoryBudget budget([&]
	{
		if(onProbe) onProbe();
		ProcessMemorySample sample;
		sample.headroom = {headroom, MemorySource::Injected};
		sample.sampledAt = std::chrono::steady_clock::now();
		return sample;
	}, [] { return std::chrono::steady_clock::now(); }, std::chrono::seconds(1));
	DdsFormat decoder(budget);
	Rect crop(0, 0, 2, 2);
	Bytes large(sheet(4096, 4096, false));
	large.rejectBody = true;
	require(deferred([&] { decoder.load(&large, "large", &crop); }) > 64 * 1024 * 1024,
		"cropped sprite did not request the whole DDS decode peak");
	require(large.tell() == 128 && budget.observe().pendingBytes == 0, "denial read body or leaked charge");
	require(budget.observe().pressureWarning, "DDS demand was not published for owner reclamation");
	budget.acknowledgePressureWarning(budget.observe().warningEpoch);

	auto raw = sheet(4096, 4096, false);
	uLongf compressedSize = compressBound(raw.size());
	std::vector<ui8> zipped(compressedSize);
	require(compress(zipped.data(), &compressedSize, raw.data(), raw.size()) == Z_OK, "fixture compression failed");
	zipped.resize(compressedSize);
	CCompressedStream encoded(std::make_unique<Bytes>(std::move(zipped)), false, 512 * 1024 * 1024);
	deferred([&] { decoder.load(&encoded, "compressed-large", &crop); });
	require(encoded.tell() == 128, "compressed DDS inflated its body before admission");

	Bytes small(sheet(4, 4));
	auto * surface = decoder.load(&small, "small", &crop);
	require(surface && surface->w == 2 && surface->h == 2, "actual DDS crop failed");
	const auto * pixels = static_cast<ui8 *>(surface->pixels);
	require(pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 0 && pixels[3] == 255, "DDS crop pixels changed");
	SDL_DestroySurface(surface);
	{
		allocationFault::countdown = 1;
		auto reset = vstd::makeScopeGuard([] { allocationFault::countdown = 0; });
		surface = decoder.load(nullptr, "small", &crop);
		require(surface != nullptr, "cache hit allocated replacement bookkeeping");
		SDL_DestroySurface(surface);
	}
	headroom = 16;
	bool checked = false;
	onProbe = [&]
	{
		if(checked) return;
		checked = true;
		require(decoder.reclaimMemory() == 0, "active cached sheet was reclaimed during crop admission");
	};
	surface = decoder.load(nullptr, "small", &crop);
	onProbe = {};
	require(surface && checked, "cached crop required another whole-sheet reservation");
	SDL_DestroySurface(surface);
	require(decoder.reclaimMemory(1) == 64 && decoder.reclaimMemory() == 0, "idle DDS backing was not released exactly once");
	require(decoder.load(nullptr, "small", &crop) == nullptr, "trimmed sheet remained cached");

	headroom = 1024 * 1024;
	Bytes retained(sheet(4, 4));
	SDL_DestroySurface(decoder.load(&retained, "old", &crop));
	int probes = 0;
	onProbe = [&] { headroom = ++probes == 1 ? 0 : 1024 * 1024; };
	Bytes recovered(sheet(4, 4));
	surface = decoder.load(&recovered, "new", &crop);
	onProbe = {};
	require(surface && probes == 2 && decoder.load(nullptr, "old", &crop) == nullptr,
		"DDS denial did not trim its idle cache and retry fresh admission");
	SDL_DestroySurface(surface);

	for(auto dimensions : {std::pair{UINT32_MAX, UINT32_MAX}, std::pair{32768u, 32768u}, std::pair{0u, 4u}})
	{
		Bytes invalid(sheet(dimensions.first, dimensions.second, false));
		invalid.rejectBody = true;
		require(decoder.load(&invalid, "invalid", &crop) == nullptr, "overflowing DDS metadata was accepted");
	}
	Bytes truncated(std::vector<ui8>(7));
	require(decoder.load(&truncated, "truncated") == nullptr, "truncated DDS header accepted");
	Bytes truncatedBody(sheet(4, 4, false));
	require(decoder.load(&truncatedBody, "truncated-body") == nullptr, "truncated DDS body accepted");

	SDL_malloc_func allocate;
	SDL_calloc_func zeroAllocate;
	SDL_realloc_func reallocate;
	SDL_free_func free;
	SDL_GetMemoryFunctions(&allocate, &zeroAllocate, &reallocate, &free);
	savedCalloc = zeroAllocate;
	savedMalloc = allocate;
	savedRealloc = reallocate;
	SDL_SetError("initialize fixture thread error storage");
	failNextAllocation = true;
	SDL_SetMemoryFunctions(+[](size_t size) -> void *
	{
		if(std::exchange(failNextAllocation, false)) return nullptr;
		return savedMalloc(size);
	}, +[](size_t count, size_t size) -> void *
	{
		if(std::exchange(failNextAllocation, false)) return nullptr;
		return savedCalloc(count, size);
	}, +[](void * data, size_t size) -> void *
	{
		if(std::exchange(failNextAllocation, false)) return nullptr;
		return savedRealloc(data, size);
	}, free);
	{
		auto restore = vstd::makeScopeGuard([&] { SDL_SetMemoryFunctions(allocate, zeroAllocate, reallocate, free); });
		require(deferred([&] { decoder.load(nullptr, "new", &crop); }) == 16, "surface failure was not deferred safely");
	}
	require(budget.observe().pendingBytes == 0, "DDS surface failure leaked its reservation");
	for(size_t failingAllocation : {size_t{1}, size_t{2}, size_t{3}})
	{
		DdsFormat transaction(budget);
		if(failingAllocation != 3)
		{
			Bytes prior(sheet(4, 4));
			SDL_DestroySurface(transaction.load(&prior, "prior", &crop));
		}
		Bytes failing(sheet(4, 4));
		allocationFault::afterDecodedLog = failingAllocation;
		{
			auto reset = vstd::makeScopeGuard([] { allocationFault::countdown = allocationFault::afterDecodedLog = 0; });
			require(deferred([&] { transaction.load(&failing, "insertion", &crop); }) != 0,
				"bookkeeping failure did not preserve deferred allocation demand");
		}
		require(failing.tell() == 136 && budget.observe().pendingBytes == 0,
			"bookkeeping failure preceded decode or leaked its ticket");
		if(failingAllocation != 3)
		{
			surface = transaction.load(nullptr, "prior", &crop);
			require(surface != nullptr, "failed insertion damaged an existing cached sheet");
			SDL_DestroySurface(surface);
		}
		require(transaction.reclaimMemory() == (failingAllocation == 3 ? 0 : 64),
			"failed insertion left orphan bookkeeping or wrong byte accounting");
		Bytes retry(sheet(4, 4));
		surface = transaction.load(&retry, "insertion", &crop);
		require(surface != nullptr, "DDS retry failed after bookkeeping rollback");
		SDL_DestroySurface(surface);
		require(transaction.reclaimMemory() == 64, "retried DDS sheet was not reclaimable");
	}

	MemoryBudget unknown([] { return ProcessMemorySample{}; }, [] { return std::chrono::steady_clock::now(); }, std::chrono::seconds(1));
	DdsFormat desktop(unknown);
	Bytes legacy(sheet(4, 4));
	surface = desktop.load(&legacy, "unknown", &crop);
	require(surface != nullptr, "desktop unknown-headroom legacy path changed");
	SDL_DestroySurface(surface);
}
}
vstd::CLoggerBase * logGlobal = &logger;

int main()
{
	try { run(); std::cout << "DDS admission: 10 scenarios passed\n"; }
	catch(const std::exception & error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
