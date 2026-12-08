/* CPU surface-ownership checks using production crop, optimizer, shadow and flip bodies. */
#include "Global.h"
#include "lib/memory/MemoryBudget.h"
#include "lib/ScopeGuard.h"
#include "clientsdl3/render/SDLImageScaler.h"
#include "clientsdl3/render/SDL_Extensions.h"
#include "clientsdl3/render/SDLImageLoader.h"
#include <SDL3/SDL.h>
#include <tbb/parallel_for.h>
#include <tbb/parallel_reduce.h>
#include <iostream>

namespace
{
int liveTemporarySurfaces=0;
std::array<SDL_Surface *,64> tracked{};
bool failSurface=false, failDuplicate=false, failBlur=false;
bool failClone=false,failLoaderPalette=false,failDefAfterInit=false;
int liveClonedPalettes=0;
std::array<SDL_Palette *,64> clones{};
SDL_Palette * clonePalette(int count)
{
	if(failClone)return nullptr;
	auto * palette=SDL_CreatePalette(count);
	if(palette){auto slot=std::find(clones.begin(),clones.end(),nullptr);if(slot==clones.end())throw std::runtime_error("palette tracking capacity");*slot=palette;++liveClonedPalettes;}
	return palette;
}
void destroyClone(SDL_Palette * palette)
{
	auto slot=std::find(clones.begin(),clones.end(),palette);
	if(palette && slot!=clones.end()){*slot=nullptr;--liveClonedPalettes;}
	SDL_DestroyPalette(palette);
}
SDL_Palette * loaderPalette(int count){return failLoaderPalette?nullptr:SDL_CreatePalette(count);}
struct CtorLogger{template<class... A>void error(const char *,A...){}} ctorLogger;
void traceLargeSurface(const void *,SDL_Surface *,const char *){}
void require(bool value,const char * message){if(!value)throw std::runtime_error(message);}
void SDLCALL surfaceReleased(void * context,void *)
{
	*static_cast<SDL_Surface **>(context)=nullptr;
	--liveTemporarySurfaces;
}
SDL_Surface * track(SDL_Surface * surface)
{
	if(!surface)return nullptr;
	auto slot=std::find(tracked.begin(),tracked.end(),nullptr);
	require(slot!=tracked.end(),"surface tracking capacity exceeded");
	*slot=surface; ++liveTemporarySurfaces;
	require(SDL_SetPointerPropertyWithCleanup(SDL_GetSurfaceProperties(surface),"vcmi.test.surface",surface,surfaceReleased,&*slot),"cannot track surface lifetime");
	return surface;
}
SDL_Surface * createSurface(int w,int h,SDL_PixelFormat format)
{
	if(failSurface){SDL_SetError("injected SDL surface allocation failure");return nullptr;}
	return track(SDL_CreateSurface(w,h,format));
}
SDL_Surface * duplicateSurface(SDL_Surface * source)
{
	if(failDuplicate){SDL_SetError("injected SDL duplicate allocation failure");return nullptr;}
	return track(SDL_DuplicateSurface(source));
}
}
namespace CSDL_Ext
{
const SDL_PixelFormatDetails * getFormat(const SDL_Surface * s){return SDL_GetPixelFormatDetails(s->format);}
SDL_Palette * getPalette(const SDL_Surface * s){return SDL_GetSurfacePalette(const_cast<SDL_Surface *>(s));}
int getBytesPerPixel(const SDL_Surface * s){return getFormat(s)->bytes_per_pixel;}
uint32_t getPixel(SDL_Surface * s,const int & x,const int & y,bool)
{
	uint32_t value=0; const auto bpp=getBytesPerPixel(s);
	std::memcpy(&value,static_cast<uint8_t *>(s->pixels)+y*s->pitch+x*bpp,bpp); return value;
}
SDL_Rect toSDL(const Rect & r){return SDL_Rect{r.x,r.y,r.w,r.h};}
}
#define SDL_CreateSurface createSurface
#include "ShadowNewSurface.inc"
#undef SDL_CreateSurface
#define SDL_DuplicateSurface duplicateSurface
#include "ShadowFlips.inc"
#undef SDL_DuplicateSurface
#include "ShadowOptimizer.inc"
#define boxBlur productionBoxBlur
#include "ShadowHelpers.inc"
#undef boxBlur
void boxBlur(SDL_Surface * surface)
{
	if(failBlur)throw std::bad_alloc(); // The allocation at this boundary is the blur scratch vector.
	productionBoxBlur(surface);
}
#include "ShadowDraw.inc"
#include "ShadowOutline.inc"
#include "ShadowGenerationPeak.inc"
ResourcePath::ResourcePath(const std::string & value,EResType kind):type(kind),name(value),originalName(value){}
class CDefFile
{
public:
	std::string getName(size_t, size_t) const { return "test-frame"; }
	void loadFrame(size_t, size_t, SDLImageLoader &) const;
};
namespace BitmapHandler
{
SDL_Surface * loadBitmap(const ImagePath & path)
{
	if(path.getName()=="missing")return nullptr;
	const bool indexed=path.getName()=="indexed";
	auto * surface=track(SDL_CreateSurface(64,64,indexed?SDL_PIXELFORMAT_INDEX8:SDL_PIXELFORMAT_ARGB8888));
	require(surface!=nullptr,"bitmap fixture failed");
	if(indexed)
	{
		auto * palette=SDL_CreatePalette(256);
		SDL_Color colors[256]{}; colors[1]={120,160,200,255};
		SDL_SetPaletteColors(palette,colors,0,256);SDL_SetSurfacePalette(surface,palette);SDL_DestroyPalette(palette);
	}
	SDL_FillSurfaceRect(surface,nullptr,0);SDL_Rect middle{24,24,16,16};
	SDL_FillSurfaceRect(surface,&middle,indexed?1:0xff80a0c0);
	return surface;
}
}
class SDLImageShared
{
public:
	SDL_Surface * surf=nullptr;
	SDL_Palette * originalPalette=nullptr;
	Point margins,fullSize;
	std::string sourceName;
	bool upscalingInProgress=false,premultipliedAlpha=false;
	std::atomic_bool scalingFailed{false};
	SDLImageShared(SDL_Surface *,bool=false);
	SDLImageShared(const ImagePath &,bool=true);
	SDLImageShared(const CDefFile *, const AnimationPath &, size_t, size_t = 0);
	~SDLImageShared(){releaseOwnedSurfaces();}
	void savePalette();
	void releaseOwnedSurfaces()noexcept;
	void optimizeSurface();
	std::shared_ptr<SDLImageShared> drawShadow(bool)const;
	std::shared_ptr<SDLImageShared> drawOutline(const ColorRGBA &,int)const;
	std::shared_ptr<SDLImageShared> generateCropped(const std::function<SDL_Surface *(SDL_Surface *)> &,int,double)const;
};
#define SDL_CreateSurface createSurface
#define SDL_CreatePalette loaderPalette
#include "ImageLoaderOwnership.inc"
#undef SDL_CreateSurface
#undef SDL_CreatePalette
void CDefFile::loadFrame(size_t,size_t,SDLImageLoader & loader)const
{
	SDL_Color colors[256]{}; colors[1]={180,120,60,255};
	loader.init(Point(16,16),Point(0,0),Point(16,16),colors);
	if(failDefAfterInit)throw std::bad_alloc();
	for(int y=0;y<16;++y){loader.load(16,ui8{1});loader.endLine();}
}
#define SDL_CreatePalette clonePalette
#define SDL_DestroyPalette destroyClone
#include "ImageSavePalette.inc"
#include "ImageReleaseOwned.inc"
#undef SDL_CreatePalette
#undef SDL_DestroyPalette
#define logGlobal (&ctorLogger)
#include "ImageConstructors.inc"
#undef logGlobal
#include "ShadowOptimizeImage.inc"
#include "ShadowGenerateCropped.inc"
#include "ShadowImageAuxMethods.inc"

void cropFailure(SDLImageShared & owner)
{
	bool failed=false;
	try{owner.generateCropped([](SDL_Surface *) -> SDL_Surface * {throw std::bad_alloc();},4,0);}
	catch(const std::bad_alloc &){failed=true;}
	require(failed,"generator failure was not injected");
	require(liveTemporarySurfaces==0,"cropped surface leaked when generator threw");
}
void blurFailure(SDLImageShared & owner)
{
	failBlur=true; bool failed=false;
	try{std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> shadow(CSDL_Ext::drawShadow(owner.surf,false),SDL_DestroySurface);}
	catch(const std::bad_alloc &){failed=true;}
	failBlur=false;
	require(failed,"blur allocation failure was not injected");
	require(liveTemporarySurfaces==0,"shadow destination leaked when blur threw");
}
void duplicateFailure(SDLImageShared & owner)
{
	failDuplicate=true;
	for(auto flip:{CSDL_Ext::horizontalFlip,CSDL_Ext::verticalFlip})
	{
		bool deferred=false;
		try{std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> result(flip(owner.surf),SDL_DestroySurface);}
		catch(const MemoryAllocationDeferred &){deferred=true;}
		require(deferred,"duplicate allocation failure did not defer");
	}
	failDuplicate=false;
	require(liveTemporarySurfaces==0,"failed mirror retained a surface");
}
void constructorFailuresReleaseOwnedData()
{
	SDLImageShared missing(ImagePath::builtin("missing"));
	SDLImageShared empty(nullptr);
	require(missing.scalingFailed && !missing.surf && !empty.scalingFailed && !empty.surf,
		"filename load failure was indistinguishable from a valid empty frame");
	bool shadowDeferred=false,outlineDeferred=false;
	try{missing.drawShadow(false);}catch(const MemoryAllocationDeferred &){shadowDeferred=true;}
	try{missing.drawOutline(ColorRGBA(255,255,255,255),1);}catch(const MemoryAllocationDeferred &){outlineDeferred=true;}
	require(shadowDeferred && outlineDeferred && !empty.drawShadow(false)
		&& !empty.drawOutline(ColorRGBA(255,255,255,255),1),"auxiliary generation erased filename failure or rejected an empty frame");
	for(const char * path:{"rgba","indexed"}) for(int retry=0;retry<32;++retry)
	{
		failSurface=true;bool failed=false;
		try{SDLImageShared image(ImagePath::builtin(path));}catch(const MemoryAllocationDeferred &){failed=true;}
		failSurface=false;
		require(failed && liveTemporarySurfaces==0 && liveClonedPalettes==0,"filename constructor retained bitmap or palette after optimizer failure");
	}
	auto * source=BitmapHandler::loadBitmap(ImagePath::builtin("indexed"));
	const auto refs=source->refcount;const auto paletteRefs=SDL_GetSurfacePalette(source)->refcount;
	failClone=true;bool failed=false;
	try{SDLImageShared image(source);}catch(const MemoryAllocationDeferred &){failed=true;}
	failClone=false;
	require(failed && source->refcount==refs && SDL_GetSurfacePalette(source)->refcount==paletteRefs && liveClonedPalettes==0,"borrowed surface lost a reference on palette failure");
	SDL_DestroySurface(source);
	CDefFile def;
	for(int mode=0;mode<3;++mode)
	{
		failDefAfterInit=mode==0;failLoaderPalette=mode==1;failClone=mode==2;failed=false;
		try{SDLImageShared image(&def, AnimationPath::builtin("fixture"), 0);}catch(const MemoryAllocationDeferred &){failed=true;}catch(const std::bad_alloc &){failed=true;}
		failDefAfterInit=failLoaderPalette=failClone=false;
		require(failed && liveTemporarySurfaces==0 && liveClonedPalettes==0,"DEF constructor published or retained incomplete resources");
	}
}

int main(int argc,char ** argv)
{
	try
	{
		auto * source=SDL_CreateSurface(64,64,SDL_PIXELFORMAT_ARGB8888); // A 4x 16x16 source.
		require(source!=nullptr,"source allocation failed");
		SDL_FillSurfaceRect(source,nullptr,0); SDL_Rect content{24,24,16,16};
		SDL_FillSurfaceRect(source,&content,0xffa08060); SDL_Rect marker{25,26,3,5}; SDL_FillSurfaceRect(source,&marker,0xff2030e0);
		SDLImageShared owner(source); SDL_DestroySurface(source);
		if(argc>1 && std::string(argv[1])=="--blur"){blurFailure(owner);return 0;}
		if(argc>1 && std::string(argv[1])=="--duplicate"){duplicateFailure(owner);return 0;}
		constructorFailuresReleaseOwnedData();
		cropFailure(owner); blurFailure(owner); duplicateFailure(owner);
		const uint64_t peak=generatedImageAllocationPeak(Point(4096,4096));
		require(peak >= 192ull*1024*1024, "4x generated extent undercounted peak allocation");
		require(generatedImageAllocationPeak(Point(INT_MAX,INT_MAX))==std::numeric_limits<uint64_t>::max(),"generated peak overflowed");
		MemoryBudget budget([] {ProcessMemorySample s; s.headroom={192ull*1024*1024,MemorySource::Injected};s.sampledAt=std::chrono::steady_clock::now();return s;},[]{return std::chrono::steady_clock::now();},std::chrono::seconds(1));
		auto reservation=budget.tryReserve(peak); bool generated=false;
		if(reservation.admission()!=MemoryAdmission::Denied) generated=true;
		require(!generated,"4x generator ran despite denied actual extent");
		for(auto flip:{CSDL_Ext::horizontalFlip,CSDL_Ext::verticalFlip})
		{
			std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> flipped(flip(owner.surf),SDL_DestroySurface);
			for(int y=0;y<owner.surf->h;++y) for(int x=0;x<owner.surf->w;++x)
			{
				const int sourceX=flip==CSDL_Ext::verticalFlip?owner.surf->w-1-x:x;
				const int sourceY=flip==CSDL_Ext::horizontalFlip?owner.surf->h-1-y:y;
				require(CSDL_Ext::getPixel(flipped.get(),x,y)==CSDL_Ext::getPixel(owner.surf,sourceX,sourceY),"recovered mirror changed orientation");
			}
		}
		failSurface=true; bool deferred=false;
		try{owner.generateCropped([](SDL_Surface * cut){return CSDL_Ext::drawShadow(cut,false);},4,0);}
		catch(const MemoryAllocationDeferred &){deferred=true;}
		failSurface=false;
		require(deferred && liveTemporarySurfaces==0,"surface allocation failure was not cleanly deferred");
		for(bool shear:{false,true})
		{
			const auto generate=[shear](SDL_Surface * cut){return CSDL_Ext::drawShadow(cut,shear);};
			auto reference=owner.generateCropped(generate,4,shear?CSDL_Ext::shadowShearX:0);
			std::vector<uint8_t> pixels(static_cast<uint8_t *>(reference->surf->pixels),static_cast<uint8_t *>(reference->surf->pixels)+reference->surf->pitch*reference->surf->h);
			auto recovered=owner.generateCropped(generate,4,shear?CSDL_Ext::shadowShearX:0);
			require(reference->fullSize==recovered->fullSize && reference->margins==recovered->margins
				&& reference->surf->w==recovered->surf->w && reference->surf->h==recovered->surf->h
				&& std::memcmp(pixels.data(),recovered->surf->pixels,pixels.size())==0,"shadow recovery changed CPU pixels");
		}
		require(liveTemporarySurfaces==0,"successful shadow retained a temporary surface");
		SDL_FillSurfaceRect(owner.surf,nullptr,0);
		auto empty=owner.generateCropped([](SDL_Surface * cut){return CSDL_Ext::drawShadow(cut,false);},4,0);
		require(empty && !empty->surf && empty->fullSize==owner.fullSize && liveTemporarySurfaces==0,"valid empty shadow was lost");
		std::cout<<"Shadow ownership: crop/blur/surface/duplicate failure cleanup and 4x CPU recovery passed\n";
	}
	catch(const std::exception & error){std::cerr<<error.what()<<'\n';return 1;}
}
