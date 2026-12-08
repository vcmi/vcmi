/* CPU-only dependency fixture for verbatim production admission/fallback method bodies. */
#include "Global.h"
#include "lib/memory/MemoryBudget.h"
#include "lib/ScopeGuard.h"
#include <SDL3/SDL.h>
#include <iostream>
#include <cstdio>

thread_local bool failNextImageAllocation=false;
void * operator new(std::size_t bytes)
{
	if(failNextImageAllocation){failNextImageAllocation=false;throw std::bad_alloc();}
	if(auto * value=std::malloc(bytes?bytes:1))return value;
	throw std::bad_alloc();
}
void operator delete(void * value)noexcept{std::free(value);}
void * operator new[](std::size_t bytes){return ::operator new(bytes);}
void operator delete[](void * value)noexcept{::operator delete(value);}
void * operator new(std::size_t bytes,const std::nothrow_t &)noexcept{try{return ::operator new(bytes);}catch(const std::bad_alloc &){return nullptr;}}
void operator delete(void * value,const std::nothrow_t &)noexcept{::operator delete(value);}
void * operator new[](std::size_t bytes,const std::nothrow_t & tag)noexcept{return ::operator new(bytes,tag);}
void operator delete[](void * value,const std::nothrow_t &)noexcept{::operator delete(value);}

namespace
{
thread_local std::optional<uint64_t> headroomOverride;
thread_local size_t decodedLayers = 0;
uint64_t headroom = 1024ull * 1024 * 1024;
MemoryBudget budget([] { ProcessMemorySample s; s.headroom = {headroomOverride.value_or(headroom), MemorySource::Injected}; s.sampledAt = std::chrono::steady_clock::now(); return s; }, [] { return std::chrono::steady_clock::now(); }, std::chrono::seconds(1));
bool asynchronous = false, failScale = false, failConstruct = false, emptyScale = false;
int failures = 0;
bool failScalingDiagnostic=false;
bool denyParameterPalette=false,throwParameterPreparation=false;
int ownedParameterPalettes=0;
std::array<SDL_Palette *,128> parameterPalettes{};
SDL_Palette * allocateParameterPalette(int count)
{
	if(denyParameterPalette)return nullptr;
	auto * result=SDL_CreatePalette(count);
	if(result){auto slot=std::find(parameterPalettes.begin(),parameterPalettes.end(),nullptr);if(slot==parameterPalettes.end())throw std::bad_alloc();*slot=result;++ownedParameterPalettes;}
	return result;
}
void destroyParameterPalette(SDL_Palette * palette)
{
	auto slot=std::find(parameterPalettes.begin(),parameterPalettes.end(),palette);
	if(palette && slot!=parameterPalettes.end()){*slot=nullptr;--ownedParameterPalettes;}
	SDL_DestroyPalette(palette);
}
bool failSnapshotResize=false,failSnapshotAllocation=false,expectSnapshotReservation=false;
int snapshotAttempts=0,snapshotCopies=0;
void require(bool value, const char * message) { if(!value) throw std::runtime_error(message); }
struct Logger { template<class... A> void error(const char *, A...) { if(failScalingDiagnostic)throw std::bad_alloc(); ++failures; } } logger;
auto * fixtureLog = &logger;
struct Setting { Setting & operator[](const char *) { return *this; } bool Bool() const { return asynchronous; } } settings;
}

enum class EScalingAlgorithm { NEAREST, XBRZ_ALPHA };
enum class EImageBlitMode { OPAQUE, WITH_SHADOW, WITH_SHADOW_AND_SELECTION, ONLY_SHADOW, ONLY_SHADOW_HIDE_FLAG_COLOR, ONLY_SHADOW_HIDE_SELECTION, ONLY_FLAG_COLOR, ONLY_SELECTION, GRAYSCALE_BODY_HIDE_SELECTION };
struct Point { int x = 0, y = 0; Point() = default; Point(int x, int y):x(x),y(y){} Point operator*(int f) const {return Point(x*f,y*f);} bool operator==(const Point & p)const{return x==p.x && y==p.y;} };
struct Rect { Point top, size; Rect(Point p, Point s):top(p),size(s){} Point dimensions() const {return size;} Point topLeft() const{return top;} };
struct ImagePath{std::string value;std::string getOriginalName()const{return value;}};
namespace BitmapHandler{SDL_Surface * loadBitmap(const ImagePath &){return nullptr;}}
class SDLImageShared;
struct PlayerColor;
struct ImageLocator;
struct BaseImage { virtual ~BaseImage() = default; virtual bool isLoading() const {return false;} virtual size_t bytesUsed()const{return 64;} virtual Point dimensions()const{return Point(4,4);} virtual std::shared_ptr<const BaseImage> scaleInteger(int,SDL_Palette *,EImageBlitMode)const{return nullptr;} virtual std::shared_ptr<const BaseImage> scaleTo(const Point &,SDL_Palette *)const{return nullptr;} };
class SDLImageScaler
{
	SDL_Surface * source;
	SDL_Surface * result = nullptr;
	Rect dimensions;
public:
	static int factor;
	static float sharpness;
	SDLImageScaler(SDL_Surface * s, Rect d, bool):source(s),dimensions(d) { if(failConstruct) throw std::runtime_error("injected conversion failure"); if(source) ++source->refcount; }
	~SDLImageScaler() { SDL_DestroySurface(source); SDL_DestroySurface(result); }
	void scaleSurfaceIntegerFactor(int f, EScalingAlgorithm)
	{
		factor = f;
		if(failScale) throw std::runtime_error("injected worker allocation failure");
		result = SDL_CreateSurface(source->w*f, source->h*f, SDL_PIXELFORMAT_ARGB8888);
		if(!result) throw std::runtime_error(SDL_GetError());
		SDL_BlitSurfaceScaled(source, nullptr, result, nullptr, SDL_SCALEMODE_NEAREST);
		dimensions = Rect(Point{}, Point(dimensions.size.x*f, dimensions.size.y*f));
	}
	void scaleSurface(Point target, EScalingAlgorithm)
	{
		if(failScale) throw std::runtime_error("injected resize failure");
		if(emptyScale) return;
		result=SDL_CreateSurface(target.x,target.y,SDL_PIXELFORMAT_ARGB8888);
		if(!result) throw std::runtime_error(SDL_GetError());
		SDL_BlitSurfaceScaled(source,nullptr,result,nullptr,SDL_SCALEMODE_NEAREST);
		dimensions=Rect(Point{},target);
	}
	void sharpenResult(float value) { sharpness = value; }
	SDL_Surface * acquireResultSurface() { return std::exchange(result, nullptr); }
	const Rect & getResultDimensions() const { return dimensions; }
};
int SDLImageScaler::factor = 0;
float SDLImageScaler::sharpness = 0;
enum class CanvasScalingPolicy{AUTO};
class CanvasImage;
struct PlaceholderDrawCounts{uint32_t total=0,memoryDeferred=0;};
struct RenderHandler
{
	static int placeholders;
	static int memoryDeferred;
	PlaceholderDrawCounts getPlaceholderDrawCount()const{return {static_cast<uint32_t>(placeholders),static_cast<uint32_t>(memoryDeferred)};}
	std::shared_ptr<CanvasImage> createImage(const Point &,CanvasScalingPolicy);
	std::shared_ptr<SDLImageShared> exactMatch;
	size_t decodeFailureAt=0;
	bool badAllocDecode=false;
	uint64_t lastPreparedBytes=0;
	std::shared_ptr<SDLImageShared> nativeGrayFile;
	bool denyDerivedGray=false;
	size_t nativeGrayQueries=0;
	std::shared_ptr<SDLImageShared> loadScaledImage(const ImageLocator &);
	void prepareImageAllocation(uint64_t bytes, bool requiredAllocation = true)
	{
		(void)requiredAllocation;
		lastPreparedBytes = bytes;
	}
	MemoryBudget::Reservation reserveImageMemory(uint64_t bytes) { return budget.tryReserve(bytes); }
	static void notifyPlaceholderDrawn() { ++placeholders; }
	static void notifyMemoryDeferredDrawn() { ++placeholders;++memoryDeferred; }
};
int RenderHandler::placeholders = 0;
int RenderHandler::memoryDeferred = 0;
struct Screen { bool sharpen = true; float strength = 0.25; int getScalingFactor()const{return 2;} bool isSharpeningEnabled() const {return sharpen;} float getSharpeningStrength() const {return strength;} };
struct Runner { std::function<void()> task; template<class F> void run(F f) {task = std::move(f);} };
struct Engine { RenderHandler render; Screen screen; Runner runner; RenderHandler & renderHandler(){return render;} Screen & screenHandler(){return screen;} Runner & async(){return runner;} } engine;
auto * ENGINE = &engine;
void traceLargeSurface(const void *, SDL_Surface *, const char *) {}
class SDLImageShared : public BaseImage, public std::enable_shared_from_this<SDLImageShared>
{
public:
	SDL_Surface * surf = nullptr;
	SDL_Palette * originalPalette=nullptr;
	uint64_t textureRequired=0;
	uint64_t textureBytesRequired(SDL_Palette *)const{return textureRequired;}
	Point fullSize, margins;
	std::string sourceName;
	std::atomic_bool upscalingInProgress{false}, scalingFailed{false};
	bool asyncUpscale = true;
	SDLImageShared(const ImagePath &,bool=true);
	void savePalette(){}
	void optimizeSurface(){}
	void releaseOwnedSurfaces()noexcept{SDL_DestroySurface(std::exchange(surf,nullptr));if(originalPalette)SDL_DestroyPalette(std::exchange(originalPalette,nullptr));}
	explicit SDLImageShared(SDL_Surface * source):surf(source) { if(surf) { ++surf->refcount; fullSize = Point(surf->w,surf->h); } }
	~SDLImageShared() override { SDL_DestroySurface(surf); }
	mutable std::function<void()> afterLoadingRead;
	bool isLoading() const override
	{
		const bool loading=upscalingInProgress.load();
		if(afterLoadingRead) {auto publish=std::exchange(afterLoadingRead,{});publish();}
		return loading;
	}
	size_t bytesUsed()const override{return sizeof(SDLImageShared)+(surf?static_cast<size_t>(surf->h)*surf->pitch:0);}
	bool getAsyncUpscale() const { return asyncUpscale; }
	std::shared_ptr<const BaseImage> scaleTo(const Point &,SDL_Palette *)const override;
	std::shared_ptr<const BaseImage> scaleInteger(int factor,SDL_Palette *,EImageBlitMode)const override {return surf?createScaled(this,factor,EScalingAlgorithm::NEAREST):shared_from_this();}
	static std::shared_ptr<SDLImageShared> createScaled(const SDLImageShared *, int, EScalingAlgorithm);
};
using ISharedImage=BaseImage;
namespace CSDL_Ext {
const SDL_Palette * getPalette(SDL_Surface * s){return SDL_GetSurfacePalette(s);}
const SDL_PixelFormatDetails * getFormat(SDL_Surface * s){return SDL_GetPixelFormatDetails(s->format);}
void setColorKey(SDL_Surface *,SDL_Color){}
void setDefaultColorKey(SDL_Surface *){}
}
#define logGlobal fixtureLog
#include "ImageScaleWork.inc"
#include "ImageResize.inc"
#include "ImageFilenameConstructor.inc"
#undef logGlobal

struct ColorRGBA { uint8_t r=255,g=255,b=255,a=255; static constexpr int ALPHA_TRANSPARENT=0; };
namespace Colors { const ColorRGBA WHITE_TRUE{}; }
struct ImageFlip { bool x, y; };
struct PlayerColor { int value=-1; static constexpr int PLAYER_LIMIT_I=8; int getNum() const{return value;} bool operator!=(const PlayerColor & p)const{return value!=p.value;} bool operator==(const PlayerColor & p)const{return value==p.value;} static const PlayerColor CANNOT_DETERMINE; };
const PlayerColor PlayerColor::CANNOT_DETERMINE{};
struct ScalableImageParameters { ScalableImageParameters()=default; ScalableImageParameters(const SDL_Palette *,EImageBlitMode); ~ScalableImageParameters(); void preparePalette(const SDL_Palette *,EImageBlitMode){require(palette!=nullptr,"palette preparation received a null allocation");if(throwParameterPreparation)throw std::bad_alloc();} void playerColored(PlayerColor){} void adjustPalette(const SDL_Palette *,EImageBlitMode,int,int){} bool flipVertical=false,flipHorizontal=false; PlayerColor player; uint8_t alphaValue=255; SDL_Palette * palette=nullptr; ColorRGBA colorMultiplier,ovelayColorMultiplier,effectColorMultiplier{255,255,255,0}; };
#define SDL_CreatePalette allocateParameterPalette
#define SDL_DestroyPalette destroyParameterPalette
#include "ImageParametersCtor.inc"
#include "ImageParametersDtor.inc"
#undef SDL_CreatePalette
#undef SDL_DestroyPalette
bool drawsOnlyExtraLayers(EImageBlitMode layer, const SDL_Palette *) {return layer==EImageBlitMode::ONLY_SHADOW;}
struct ImageLocator { std::optional<int> image,defFile,generateShadow,generateOverlay; int defFrame=-1,defGroup=-1; EImageBlitMode layer=EImageBlitMode::OPAQUE; int scalingFactor=0; PlayerColor playerColored; };
const BaseImage * failFlipImage=nullptr;
std::shared_ptr<SDLImageShared> RenderHandler::loadScaledImage(const ImageLocator & request)
{
	++decodedLayers;
	if(decodeFailureAt && decodedLayers==decodeFailureAt)
	{
		if(badAllocDecode)throw std::bad_alloc();
		throw MemoryAllocationDeferred(65536);
	}
	if(request.layer==EImageBlitMode::GRAYSCALE_BODY_HIDE_SELECTION)
	{
		if(request.scalingFactor==1){++nativeGrayQueries;return nativeGrayFile;}
		if(denyDerivedGray)throw MemoryAllocationDeferred(256);
	}
	return exactMatch;
}
class ScalableImageShared
{
public:
	static constexpr int scalingSize=5,maxFlips=4;
	using ImageType=std::shared_ptr<const BaseImage>;
	using FlippedImages=std::array<ImageType,4>;
	struct ScaledImage {FlippedImages body,shadow,overlay,bodyGrayscale;std::array<ImageType,9> playerColored;};
	std::array<ScaledImage,5> scaled;
	ImageLocator locator;
	ImageType hdResource;
	bool queryHDFile=false;
	int sourceDraws=0;
	bool variantsReleased=false,permanent=false;
	std::atomic<uint32_t> preparingImages{0};
	mutable std::atomic<size_t> measuredBytes{sizeof(ScalableImageShared)};
	size_t bytesUsed()const;
	bool hasLoadingVariants()const;
	mutable std::atomic_bool memoryDrawDeferred{false},memoryLoadDeferred{false};
	std::chrono::steady_clock::time_point nextMemoryRetry{};
	std::array<std::array<bool,10>,5> layersPrepared{};
	std::array<bool,5> effectsPrepared{};
	static size_t preparationIndex(PlayerColor color){return color==PlayerColor::CANNOT_DETERMINE?0:2+color.getNum();}
	Point dimensions()const {return std::dynamic_pointer_cast<const SDLImageShared>(scaled[1].body[0])->fullSize;}
	SDL_Palette * indexedPalette=nullptr;
	const SDL_Palette * getPalette() const{return indexedPalette;}
	std::shared_ptr<const BaseImage> loadOrGenerateImage(EImageBlitMode,int8_t,PlayerColor,ImageType)const;
	const ImageType & selectFlipped(FlippedImages & images, const ScalableImageParameters & parameters)
	{
		if((parameters.flipHorizontal || parameters.flipVertical) && images[0].get()==failFlipImage)
			throw MemoryAllocationDeferred(256);
		return images[0];
	}
	enum class VariantReadiness { Ready, Loading, Failed };
	VariantReadiness variantReadiness(int,const ScalableImageParameters &) const;
	void loadScaledImages(int factor, PlayerColor color, bool = false)
	{
		auto & ready=layersPrepared[factor][preparationIndex(color)];
		if(ready) return;
		if(factor==1) {ready=true;return;}
		auto base=std::dynamic_pointer_cast<const SDLImageShared>(scaled[1].body[0]);
		auto & target=color==PlayerColor::CANNOT_DETERMINE?scaled[factor].body[0]:scaled[factor].playerColored[1+color.getNum()];
		if(!target)
		{
			if(queryHDFile)target=loadOrGenerateImage(locator.layer,factor,color,base);
			else if(hdResource){auto ticket=budget.tryReserve(4096);if(ticket.admission()!=MemoryAdmission::Denied)target=hdResource;}
			else target=SDLImageShared::createScaled(base.get(),factor,EScalingAlgorithm::NEAREST);
		}
		if(!target) memoryDrawDeferred=true;
		ready=!memoryDrawDeferred.load();
	}
	void draw(SDL_Surface * where,const Point &,const Rect *,const ScalableImageParameters & parameters,int factor)
	{
		++sourceDraws;
		const auto paint=[&](const auto & layer,const ColorRGBA & color,uint8_t alpha,const auto &)
		{
			auto sdl=std::dynamic_pointer_cast<const SDLImageShared>(layer);require(sdl && sdl->surf,"snapshot source missing");
			SDL_SetSurfaceColorMod(sdl->surf,color.r,color.g,color.b);SDL_SetSurfaceAlphaMod(sdl->surf,alpha);
			SDL_SetSurfaceBlendMode(sdl->surf,SDL_BLENDMODE_BLEND);
			return SDL_BlitSurfaceScaled(sdl->surf,nullptr,where,nullptr,SDL_SCALEMODE_NEAREST);
		};
		forEachLayer(factor,parameters,false,false,paint,paint);
	}
	void prepareEffectImage(int factor);
	void releaseMemory();
	template<class DrawScaled,class DrawNative> bool forEachLayer(int,const ScalableImageParameters &,bool,bool,const DrawScaled &,const DrawNative &);
};
#include "ImageBytesUsed.inc"
#include "ImageAnyLoading.inc"
#include "ImageVariantReadiness.inc"
#include "ImageFallback.inc"
#include "ImageRelease.inc"
#include "ImageLayerAdmission.inc"
#include "ImagePrepareEffect.inc"

struct ColorFilter
{
	static int genMuxerShifter(std::array<float,4>,std::array<float,4>,std::array<float,4>,float){return 0;}
	static int genRangeShifter(float,float,float,float,float,float){return 0;}
	static int genCombined(int,int){return 0;}
	static int genInterpolated(int,int,float){return 0;}
	static int genEmptyShifter(){return 0;}
};
class ScalableImageInstance;
class CanvasImage
{
public:
	SDL_Surface * surface=nullptr;
	Point logicalSize;
	struct Canvas{CanvasImage * owner;void draw(const ScalableImageInstance &,const Point &);};
	explicit CanvasImage(Point size):logicalSize(size)
	{
		if(failSnapshotAllocation)throw MemoryAllocationDeferred(4096);
		surface=SDL_CreateSurface(size.x*2,size.y*2,SDL_PIXELFORMAT_ARGB8888);require(surface,"snapshot allocation failed");SDL_FillSurfaceRect(surface,nullptr,0);
	}
	~CanvasImage(){SDL_DestroySurface(surface);}
	Canvas getCanvas(){return Canvas{this};}
	Point dimensions()const{return logicalSize;}
	void scaleTo(Point size,EScalingAlgorithm)
	{
		if(expectSnapshotReservation)require(budget.observe().pendingBytes>0,"snapshot ticket ended before resize");
		if(failSnapshotResize)throw MemoryAllocationDeferred(4096);
		auto * target=SDL_CreateSurface(size.x*2,size.y*2,SDL_PIXELFORMAT_ARGB8888);require(target,"snapshot resize failed");
		SDL_BlitSurfaceScaled(surface,nullptr,target,nullptr,SDL_SCALEMODE_NEAREST);SDL_DestroySurface(surface);surface=target;logicalSize=size;
	}
	void draw(SDL_Surface * where,const Point &,const Rect *,int)const{SDL_SetSurfaceBlendMode(surface,SDL_BLENDMODE_NONE);SDL_BlitSurface(surface,nullptr,where,nullptr);}
};
std::shared_ptr<CanvasImage> RenderHandler::createImage(const Point & size,CanvasScalingPolicy){++snapshotAttempts;return std::make_shared<CanvasImage>(size);}
class ScalableImageInstance
{
public:
	std::shared_ptr<ScalableImageShared> image;
	mutable std::shared_ptr<CanvasImage> scaledImage;
	struct PendingRescale{Point size;EScalingAlgorithm algorithm;std::chrono::steady_clock::time_point retryAt;};
	mutable std::optional<PendingRescale> pendingRescale;
	mutable bool rebuildingScaledImage=false;
	void rebuildScaledImage(const Point &,EScalingAlgorithm)const;
	void retryScaledImage()const;
	void scaleTo(const Point &,EScalingAlgorithm);
	Point dimensions()const;
	void draw(SDL_Surface *,const Point &,const Rect *,int)const;
	ScalableImageParameters parameters;
	EImageBlitMode blitMode=EImageBlitMode::WITH_SHADOW_AND_SELECTION;
	void setEffectColor(const ColorRGBA &);
};
#include "ImageSetEffect.inc"
struct InstanceBudget{static MemoryBudget & instance(){return budget;}};
#define MemoryBudget InstanceBudget
#include "ImageInstanceScale.inc"
#undef MemoryBudget
#include "ImageInstanceDimensions.inc"
#include "ImageInstanceDraw.inc"
void CanvasImage::Canvas::draw(const ScalableImageInstance & instance,const Point & pos)
{
	if(expectSnapshotReservation)require(budget.observe().pendingBytes>0,"snapshot ticket ended before source copy");
	++snapshotCopies;instance.draw(owner->surface,pos,nullptr,2);
}

std::shared_ptr<SDLImageShared> image(uint32_t color)
{
	auto * surface=SDL_CreateSurface(4,4,SDL_PIXELFORMAT_ARGB8888);
	require(surface!=nullptr,"surface allocation failed"); SDL_FillSurfaceRect(surface,nullptr,color);
	auto result=std::make_shared<SDLImageShared>(surface); SDL_DestroySurface(surface); return result;
}

std::vector<uint8_t> renderedNativeLayers(ScalableImageShared & owner, const ScalableImageParameters & parameters, bool fallback)
{
	auto * target=SDL_CreateSurface(8,8,SDL_PIXELFORMAT_ARGB8888);
	require(target!=nullptr,"composition target allocation failed");
	vstd::ScopeGuard release([target] {SDL_DestroySurface(target);});
	SDL_FillSurfaceRect(target,nullptr,0);
	const auto paint=[&](const auto & layer,const ColorRGBA & color,uint8_t alpha,const auto &)
	{
		auto source=std::dynamic_pointer_cast<const SDLImageShared>(layer);
		require(source && source->surf,"composition chose missing surface");
		auto * originalPalette=SDL_GetSurfacePalette(source->surf);
		if(parameters.palette) SDL_SetSurfacePalette(source->surf,parameters.palette);
		SDL_SetSurfaceColorMod(source->surf,color.r,color.g,color.b);
		SDL_SetSurfaceAlphaMod(source->surf,alpha);
		SDL_SetSurfaceBlendMode(source->surf,SDL_BLENDMODE_BLEND);
		const bool result=SDL_BlitSurfaceScaled(source->surf,nullptr,target,nullptr,SDL_SCALEMODE_NEAREST);
		if(parameters.palette)SDL_SetSurfacePalette(source->surf,originalPalette);
		return result;
	};
	owner.memoryDrawDeferred=fallback;
	owner.nextMemoryRetry=std::chrono::steady_clock::now()+std::chrono::hours(1);
	owner.layersPrepared[1][ScalableImageShared::preparationIndex(parameters.player)]=true;
	owner.effectsPrepared[1]=true;
	owner.forEachLayer(fallback?2:1,parameters,true,false,paint,paint);
	return {static_cast<uint8_t *>(target->pixels),static_cast<uint8_t *>(target->pixels)+target->h*target->pitch};
}

void nativeCompositionPreservesPixels()
{
	ScalableImageShared owner; owner.locator.layer=EImageBlitMode::WITH_SHADOW;
	owner.scaled[1].body[0]=image(0xffc04020);
	owner.scaled[1].shadow[0]=image(0x50303030);
	owner.scaled[1].bodyGrayscale[0]=image(0x90707070);
	owner.scaled[1].overlay[0]=image(0xa02070c0);
	ScalableImageParameters parameters;
	parameters.effectColorMultiplier={170,210,120,128};
	parameters.ovelayColorMultiplier={255,255,255,192};
	auto expected=renderedNativeLayers(owner,parameters,false);
	require(renderedNativeLayers(owner,parameters,true)==expected,"native grayscale/overlay fallback changed composition pixels");
	parameters.player.value=0; parameters.colorMultiplier={120,160,200,255};
	owner.scaled[1].playerColored[1]=image(0xff7020c0);
	expected=renderedNativeLayers(owner,parameters,false);
	require(renderedNativeLayers(owner,parameters,true)==expected,"colored replacement fallback applied the body effect");

	auto * indexed=SDL_CreateSurface(4,4,SDL_PIXELFORMAT_INDEX8);
	require(indexed!=nullptr,"indexed source allocation failed");
	auto * palette=SDL_CreatePalette(256);
	require(palette!=nullptr,"indexed palette allocation failed");
	vstd::ScopeGuard releasePalette([palette]{SDL_DestroyPalette(palette);});
	SDL_Color adjusted{90,130,170,100}; SDL_SetPaletteColors(palette,&adjusted,1,1);
	SDL_SetSurfacePalette(indexed,palette); SDL_FillSurfaceRect(indexed,nullptr,1);
	ScalableImageShared indexedOwner; indexedOwner.scaled[1].body[0]=std::make_shared<SDLImageShared>(indexed);
	SDL_DestroySurface(indexed); indexedOwner.indexedPalette=palette;
	ScalableImageParameters indexedParameters(palette,EImageBlitMode::OPAQUE);
	expected=renderedNativeLayers(indexedOwner,indexedParameters,false);
	indexedParameters.effectColorMultiplier={110,180,220,128}; // Already included in the adjusted palette.
	require(renderedNativeLayers(indexedOwner,indexedParameters,true)==expected,"indexed fallback painted an adjusted palette twice");
}

void parameterPaletteFailureDefersOptionalGeneration()
{
	headroom=1ull<<30;asynchronous=false;engine.render.exactMatch.reset();
	auto * original=SDL_CreatePalette(256);require(original,"original palette allocation failed");
	vstd::ScopeGuard releaseOriginal([original]{SDL_DestroyPalette(original);});
	SDL_Color colors[256]{};colors[1]={70,140,210,255};SDL_SetPaletteColors(original,colors,0,256);
	const int originalRefs=original->refcount;
	denyParameterPalette=true;bool deferred=false;
	try{ScalableImageParameters params(original,EImageBlitMode::OPAQUE);}catch(const MemoryAllocationDeferred &){deferred=true;}
	denyParameterPalette=false;
	require(deferred && ownedParameterPalettes==0 && original->refcount==originalRefs,"required parameter palette failure was not cleanly deferred");
	throwParameterPreparation=true;bool failedPreparation=false;
	try{ScalableImageParameters params(original,EImageBlitMode::OPAQUE);}catch(const std::bad_alloc &){failedPreparation=true;}
	throwParameterPreparation=false;
	require(failedPreparation && ownedParameterPalettes==0 && original->colors[1].b==210,"failed palette preparation retained or changed a palette");
	auto * surface=SDL_CreateSurface(4,4,SDL_PIXELFORMAT_INDEX8);require(surface,"indexed fixture failed");SDL_SetSurfacePalette(surface,original);SDL_FillSurfaceRect(surface,nullptr,1);
	ScalableImageShared owner;owner.queryHDFile=true;owner.indexedPalette=original;owner.scaled[1].body[0]=std::make_shared<SDLImageShared>(surface);SDL_DestroySurface(surface);
	ScalableImageParameters native(original,EImageBlitMode::OPAQUE);
	const int retained=ownedParameterPalettes;
	for(int kind=0;kind<2;++kind)
	{
		denyParameterPalette=kind==0;throwParameterPreparation=kind==1;
		owner.memoryDrawDeferred=false;owner.memoryLoadDeferred=false;
		require(!owner.loadOrGenerateImage(EImageBlitMode::ONLY_FLAG_COLOR,2,PlayerColor{},{}),"optional palette failure escaped its boundary");
		require(owner.memoryDrawDeferred && owner.memoryLoadDeferred && ownedParameterPalettes==retained,"optional palette failure leaked or lost deferral");
		denyParameterPalette=throwParameterPreparation=false;
	}
	int paints=0;const auto draw=[&](const auto & layer,const auto &,uint8_t,const auto &){++paints;return layer==owner.scaled[1].body[0];};
	owner.nextMemoryRetry=std::chrono::steady_clock::now()+std::chrono::hours(1);
	require(owner.forEachLayer(2,native,true,false,draw,draw) && paints==1,"palette failure did not retain native fallback");
	owner.nextMemoryRetry={};owner.forEachLayer(2,native,true,false,draw,draw);
	require(!owner.memoryDrawDeferred && owner.scaled[2].body[0] && ownedParameterPalettes==retained,"palette generation did not recover without retention");
}

void pressureSizeMeasurementDoesNotAllocate()
{
	ScalableImageShared owner;auto a=image(0xff123456),b=image(0xff654321);
	owner.scaled[1].body[0]=a;owner.scaled[1].body[1]=a;owner.scaled[2].shadow[0]=a;owner.scaled[3].overlay[0]=b;
	const size_t expected=sizeof(ScalableImageShared)+a->bytesUsed()+b->bytesUsed();
	bool threw=false;size_t measured=0;failNextImageAllocation=true;
	try{measured=owner.bytesUsed();}catch(const std::bad_alloc &){threw=true;}
	const bool untouched=failNextImageAllocation;failNextImageAllocation=false;
	require(!threw && untouched && measured==expected,"pressure census allocated or counted aliases twice");
	owner.preparingImages=1;failNextImageAllocation=true;measured=owner.bytesUsed();const bool guarded=failNextImageAllocation;failNextImageAllocation=false;owner.preparingImages=0;
	require(guarded && measured==expected,"preparing guard did not preserve stable allocation-free size");
	a->upscalingInProgress=true;failNextImageAllocation=true;measured=owner.bytesUsed();const bool loading=failNextImageAllocation;failNextImageAllocation=false;a->upscalingInProgress=false;
	require(loading && measured==expected,"loading guard did not preserve stable allocation-free size");
}

void requiredNativeBodyIsNeverDiscarded()
{
	headroom=1ull<<30;asynchronous=false;
	auto failed=std::make_shared<SDLImageShared>(ImagePath{"missing"});
	require(failed->scalingFailed,"native filename failure fixture did not fail");
	for(int factor:{1,2})
	{
		ScalableImageShared owner;owner.scaled[1].body[0]=failed;owner.scaled[factor].body[0]=failed;
		owner.layersPrepared[1][0]=owner.layersPrepared[factor][0]=true;
		int paints=0;const auto draw=[&](const auto &,const auto &,uint8_t,const auto &){++paints;return true;};
		const int before=RenderHandler::memoryDeferred;
		const bool complete=owner.forEachLayer(factor,ScalableImageParameters{},true,false,draw,draw);
		require(!complete && paints==0 && owner.scaled[1].body[0]==failed && RenderHandler::memoryDeferred>before,
			"failed required native body was discarded or treated as drawable");
		auto empty=std::make_shared<SDLImageShared>(nullptr);
		ScalableImageShared valid;valid.scaled[1].body[0]=empty;valid.scaled[factor].body[0]=empty;
		valid.layersPrepared[1][0]=valid.layersPrepared[factor][0]=true;
		const int normalBefore=RenderHandler::placeholders;
		require(valid.forEachLayer(factor,ScalableImageParameters{},true,false,draw,draw)
			&& valid.scaled[1].body[0]==empty && RenderHandler::placeholders==normalBefore,
			"valid empty native image became a failure");
	}
}

void failedNativeAuxiliaryFileRecovers()
{
	headroom=1ull<<30;asynchronous=false;engine.render.exactMatch.reset();
	auto failed=std::make_shared<SDLImageShared>(ImagePath{"missing"});engine.render.nativeGrayFile=failed;
	ScalableImageShared owner;owner.locator.layer=EImageBlitMode::WITH_SHADOW_AND_SELECTION;owner.scaled[1].body[0]=image(0xff607080);
	ScalableImageParameters parameters;parameters.effectColorMultiplier={180,200,160,128};
	const auto draw=[&](const auto & layer,const auto &,uint8_t,const auto &){return layer.get()!=failed.get();};
	owner.forEachLayer(2,parameters,true,false,draw,draw);
	require(owner.scaled[1].body[0] && !owner.scaled[1].bodyGrayscale[0] && !owner.effectsPrepared[1] && owner.memoryDrawDeferred,
		"failed native auxiliary wrapper was retained as a completed file miss");
	engine.render.nativeGrayFile=image(0xff707070);owner.nextMemoryRetry={};
	owner.forEachLayer(2,parameters,true,false,draw,draw);
	require(owner.scaled[1].bodyGrayscale[0]==engine.render.nativeGrayFile && owner.effectsPrepared[1] && !owner.memoryDrawDeferred,
		"same owner did not recover its failed native auxiliary file");
	engine.render.nativeGrayFile.reset();
}

void failedOptionalFileRemainsRetryable()
{
	headroom=1ull<<30;asynchronous=false;
	ScalableImageShared owner;owner.queryHDFile=true;auto base=image(0xff506070);owner.scaled[1].body[0]=base;
	auto failed=std::make_shared<SDLImageShared>(nullptr);failed->scalingFailed=true;
	engine.render.exactMatch=failed;
	ScalableImageParameters parameters;std::vector<const BaseImage *> layers;
	const auto draw=[&](const auto & layer,const auto &,uint8_t,const auto &){layers.push_back(layer.get());return true;};
	const int before=RenderHandler::placeholders;
	owner.forEachLayer(2,parameters,true,false,draw,draw);
	require(layers==std::vector<const BaseImage *>{base.get()} && RenderHandler::placeholders>before && owner.memoryDrawDeferred,
		"failed optional filename wrapper was cached as a ready empty image");
	engine.render.exactMatch=image(0xff3070c0);owner.nextMemoryRetry={};layers.clear();
	owner.forEachLayer(2,parameters,true,false,draw,draw);
	require(!owner.memoryDrawDeferred && layers==std::vector<const BaseImage *>{engine.render.exactMatch.get()},
		"optional filename wrapper did not recover after decoder success");
	engine.render.exactMatch.reset();
}

void rescaledInstanceRecoversWithoutAnotherScaleTo()
{
	asynchronous=false;headroom=0;
	auto source=std::make_shared<ScalableImageShared>();source->scaled[1].body[0]=image(0xff707070);
	auto * highSurface=SDL_CreateSurface(8,8,SDL_PIXELFORMAT_ARGB8888);require(highSurface,"HD resource failed");
	SDL_FillSurfaceRect(highSurface,nullptr,0xff2040d0);SDL_Rect detail{1,1,3,5};SDL_FillSurfaceRect(highSurface,&detail,0xffe05020);
	auto hd=std::make_shared<SDLImageShared>(highSurface);SDL_DestroySurface(highSurface);
	source->hdResource=hd;
	ScalableImageInstance instance;instance.image=source;
	instance.scaleTo(Point(128,128),EScalingAlgorithm::NEAREST);
	const auto pixels=[&](ScalableImageInstance & value,Point size)
	{
		auto * target=SDL_CreateSurface(size.x*2,size.y*2,SDL_PIXELFORMAT_ARGB8888);require(target,"rescale target failed");
		vstd::ScopeGuard release([target]{SDL_DestroySurface(target);});SDL_FillSurfaceRect(target,nullptr,0);
		value.draw(target,Point{},nullptr,2);
		return std::vector<uint8_t>(static_cast<uint8_t *>(target->pixels),static_cast<uint8_t *>(target->pixels)+target->h*target->pitch);
	};
	const auto native=pixels(instance,Point(128,128));
	require(instance.pendingRescale.has_value(),"provisional snapshot lost its retry request");
	instance.pendingRescale->retryAt={};
	const int deniedAttempts=snapshotAttempts;
	require(pixels(instance,Point(128,128))==native && snapshotAttempts==deniedAttempts,"denied retry allocated a source canvas");
	instance.pendingRescale->retryAt=std::chrono::steady_clock::now()+std::chrono::hours(1);
	const int attempts=snapshotAttempts;
	for(int frame=0;frame<60;++frame)pixels(instance,Point(128,128));
	require(snapshotAttempts==attempts,"denied snapshot retried before its deadline");
	headroom=1ull<<30;
	if(instance.pendingRescale)instance.pendingRescale->retryAt={};source->nextMemoryRetry={};
	expectSnapshotReservation=true;
	const int sourceDraws=source->sourceDraws;
	const auto restored=pixels(instance,Point(128,128));
	expectSnapshotReservation=false;
	require(source->sourceDraws>sourceDraws && budget.observe().pendingBytes==0,"snapshot retry copied itself or retained its ticket");
	require(restored!=native,"same rescaled instance kept provisional native pixels after recovery");
	require(!instance.pendingRescale,"completed snapshot remained pending");

	source->releaseMemory();headroom=0;
	instance.scaleTo(Point(64,64),EScalingAlgorithm::NEAREST);
	require(instance.dimensions()==Point(64,64),"explicit resize kept old differently-sized snapshot");
	const auto resizedNative=pixels(instance,Point(64,64));auto retained=instance.scaledImage;
	headroom=1ull<<30;failSnapshotResize=true;
	if(instance.pendingRescale)instance.pendingRescale->retryAt={};source->nextMemoryRetry={};
	require(pixels(instance,Point(64,64))==resizedNative && instance.scaledImage==retained,"failed automatic retry replaced the valid snapshot");
	instance.pendingRescale->retryAt=std::chrono::steady_clock::now()+std::chrono::hours(1);
	const int failedAttempts=snapshotAttempts;
	for(int frame=0;frame<60;++frame)pixels(instance,Point(64,64));
	require(snapshotAttempts==failedAttempts,"failed automatic retry ignored backoff");
	failSnapshotResize=false;if(instance.pendingRescale)instance.pendingRescale->retryAt={};
	const auto resizedHD=pixels(instance,Point(64,64));
	require(resizedHD!=resizedNative && !instance.pendingRescale,"resized snapshot did not restore full-quality source");
	auto referenceSource=std::make_shared<ScalableImageShared>();referenceSource->scaled[1].body[0]=source->scaled[1].body[0];referenceSource->hdResource=hd;
	ScalableImageInstance reference;reference.image=referenceSource;reference.scaleTo(Point(64,64),EScalingAlgorithm::NEAREST);
	require(pixels(reference,Point(64,64))==resizedHD,"recovered snapshot differs from fresh full-quality resize");
}

void nativeGrayscaleIsPreparedFromResource()
{
	headroom=1ull<<30; asynchronous=false; engine.render.exactMatch.reset();
	engine.render.nativeGrayFile=image(0xff707070);engine.render.denyDerivedGray=true;engine.render.nativeGrayQueries=0;
	auto owner=std::make_shared<ScalableImageShared>(); owner->locator.layer=EImageBlitMode::WITH_SHADOW_AND_SELECTION;
	owner->scaled[1].body[0]=image(0xffc03010);
	ScalableImageInstance instance;instance.image=owner;
	instance.setEffectColor(ColorRGBA{180,210,160,128});
	require(owner->scaled[1].bodyGrayscale[0]==engine.render.nativeGrayFile && engine.render.nativeGrayQueries==1,
		"public effect setter did not load native grayscale before denied upscale");
	ScalableImageShared retry;retry.locator.layer=EImageBlitMode::WITH_SHADOW_AND_SELECTION;retry.scaled[1].body[0]=owner->scaled[1].body[0];
	headroom=0; int draws=0;const auto draw=[&](const auto &,const auto &,uint8_t,const auto &){++draws;return true;};
	retry.forEachLayer(2,instance.parameters,true,false,draw,draw);
	require(retry.scaled[1].bodyGrayscale[0]==engine.render.nativeGrayFile && draws==2,
		"actual retry did not load and render native grayscale without setter");
	require(renderedNativeLayers(retry,instance.parameters,false)==renderedNativeLayers(retry,instance.parameters,true),
		"resource-prepared 2x fallback changed native effect pixels");
	engine.render.nativeGrayFile.reset();engine.render.nativeGrayQueries=0;headroom=1ull<<30;
	auto missing=std::make_shared<ScalableImageShared>();missing->locator.layer=EImageBlitMode::WITH_SHADOW_AND_SELECTION;missing->scaled[1].body[0]=owner->scaled[1].body[0];
	instance.image=missing;instance.setEffectColor(ColorRGBA{180,210,160,128});instance.setEffectColor(ColorRGBA{180,210,160,128});
	require(engine.render.nativeGrayQueries==1,"known missing native grayscale was probed on each setter");
	engine.render.denyDerivedGray=false;
}

void failedNativeFlipStaysRetryable()
{
	ScalableImageShared owner; owner.locator.layer=EImageBlitMode::WITH_SHADOW;
	auto base=image(0xff234567); owner.scaled[1].body[0]=base;
	owner.scaled[1].shadow[0]=image(0x70303030);
	owner.memoryDrawDeferred=true;
	owner.nextMemoryRetry=std::chrono::steady_clock::now()+std::chrono::hours(1);
	ScalableImageParameters parameters; parameters.flipHorizontal=true;
	failFlipImage=base.get(); int paints=0; const int before=RenderHandler::placeholders;
	const auto draw=[&](const auto &,const auto &,uint8_t,const auto &){++paints;return true;};
	const bool complete=owner.forEachLayer(2,parameters,false,false,draw,draw);
	require(!complete && paints==1 && owner.memoryDrawDeferred && RenderHandler::placeholders>before,
		"failed native mirror became a completed partial draw");
	failFlipImage=nullptr; owner.nextMemoryRetry={}; headroom=1ull<<30; asynchronous=false;
	require(owner.forEachLayer(2,parameters,false,false,draw,draw) && parameters.flipHorizontal,
		"native mirror recovery discarded requested orientation");
}

void deferredDecoderStopsCandidateSearch()
{
	headroom=1ull<<30; asynchronous=false;
	ScalableImageShared owner; owner.scaled[1].body[0]=image(0xff234567);
	engine.render.exactMatch.reset();
	for(size_t failureAt : {size_t{1},size_t{2}})
	{
		owner.memoryDrawDeferred=false; owner.memoryLoadDeferred=false; decodedLayers=0;
		engine.render.decodeFailureAt=failureAt; engine.render.lastPreparedBytes=0;
		const auto epoch=MemoryBudget::instance().observe().warningEpoch;
		auto result=owner.loadOrGenerateImage(EImageBlitMode::OPAQUE,2,PlayerColor{},{});
		require(!result && owner.memoryDrawDeferred && owner.memoryLoadDeferred && decodedLayers==failureAt,
			"deferred decoder continued into another HD candidate");
		require(engine.render.lastPreparedBytes==65536 && MemoryBudget::instance().observe().warningEpoch>epoch,
			"deferred decoder failed to request its actual allocation headroom");
	}
	owner.memoryDrawDeferred=false; owner.memoryLoadDeferred=false; decodedLayers=0;
	engine.render.decodeFailureAt=1; engine.render.badAllocDecode=true;
	require(!owner.loadOrGenerateImage(EImageBlitMode::OPAQUE,2,PlayerColor{},{}),"decoder bad_alloc escaped optional fallback");
	require(owner.memoryDrawDeferred && decodedLayers==1,"decoder bad_alloc continued candidate search");
	engine.render.decodeFailureAt=0; engine.render.badAllocDecode=false;
	owner.memoryDrawDeferred=false; owner.memoryLoadDeferred=false; decodedLayers=0;
	const auto epoch=MemoryBudget::instance().observe().warningEpoch;
	require(!owner.loadOrGenerateImage(EImageBlitMode::ONLY_FLAG_COLOR,1,PlayerColor{},{}),"absent optional native layer was not a normal miss");
	require(!owner.memoryDrawDeferred && !owner.memoryLoadDeferred && decodedLayers==1
		&& MemoryBudget::instance().observe().warningEpoch==epoch,"absent resource became memory deferral");
}

void failedPublicationUsesNativeFallback()
{
	headroom=1ull<<30; asynchronous=false; failScale=true;
	auto base=image(0xffabc123);
	ScalableImageShared synchronous; synchronous.scaled[1].body[0]=base;
	ScalableImageParameters parameters;
	std::vector<const BaseImage *> layers;
	const auto draw=[&](const auto & layer,const auto &,uint8_t,const auto &){layers.push_back(layer.get());return true;};
	int before=RenderHandler::placeholders;
	synchronous.forEachLayer(2,parameters,true,false,draw,draw);
	require(layers==std::vector<const BaseImage *>{base.get()} && RenderHandler::placeholders>before,
		"synchronous failed retry was cached as a completed empty draw");

	asynchronous=true;
	ScalableImageShared racing; racing.scaled[1].body[0]=base;
	auto pending=SDLImageShared::createScaled(base.get(),2,EScalingAlgorithm::NEAREST);
	racing.scaled[2].body[0]=pending;
	racing.layersPrepared[2][0]=true;
	// Publish failure after the caller observes loading=true but before it chooses a representation.
	pending->afterLoadingRead=[] {engine.runner.task();};
	layers.clear(); before=RenderHandler::placeholders;
	racing.forEachLayer(2,parameters,true,false,draw,draw);
	require(layers==std::vector<const BaseImage *>{base.get()} && RenderHandler::placeholders>before,
		"failure published during readiness inspection was cached as an empty draw");
	layers.clear(); before=RenderHandler::placeholders;
	racing.forEachLayer(2,parameters,true,false,draw,draw);
	require(layers==std::vector<const BaseImage *>{base.get()} && RenderHandler::placeholders>before,
		"published asynchronous failure did not keep the tile retryable");
	failScale=false; asynchronous=false; racing.nextMemoryRetry={}; layers.clear();
	racing.forEachLayer(2,parameters,true,false,draw,draw);
	require(!racing.memoryDrawDeferred && racing.scaled[2].body[0] && layers[0]!=base.get(),
		"failed asynchronous variant did not recover");
}

int main()
{
	try
	{
		auto base=image(0xff123456);
		headroom=0;
		require(!SDLImageShared::createScaled(base.get(),2,EScalingAlgorithm::NEAREST),"denied work was allocated");
		require(budget.observe().pendingBytes==0,"denied work charged pending bytes");
		headroom=1ull<<30; asynchronous=true;
		auto scaled=SDLImageShared::createScaled(base.get(),2,EScalingAlgorithm::NEAREST);
		require(scaled && scaled->isLoading() && budget.observe().pendingBytes>0,"queued work lost reservation");
		engine.screen.strength=0.9;
		engine.runner.task(); // Keep the scheduler's callable alive after completion.
		require(!scaled->isLoading() && budget.observe().pendingBytes==0,"completed callable retained its ticket");
		require(scaled->fullSize.x==8 && SDLImageScaler::factor==2 && SDLImageScaler::sharpness==0.25,"worker used mutable screen settings");
		std::vector<uint8_t> reference(static_cast<uint8_t *>(scaled->surf->pixels),static_cast<uint8_t *>(scaled->surf->pixels)+scaled->surf->h*scaled->surf->pitch);
		failScale=true;
		auto failed=SDLImageShared::createScaled(base.get(),2,EScalingAlgorithm::NEAREST); engine.runner.task();
		require(!failed->isLoading() && failed->scalingFailed && budget.observe().pendingBytes==0 && failures==1,"failed worker did not publish/release");
		auto failedDiagnostic=SDLImageShared::createScaled(base.get(),2,EScalingAlgorithm::NEAREST);
		failScalingDiagnostic=true;
		engine.runner.task();
		failScalingDiagnostic=false;
		require(!failedDiagnostic->isLoading() && failedDiagnostic->scalingFailed && budget.observe().pendingBytes==0,
			"diagnostic allocation failure escaped worker completion");
		failScale=false; asynchronous=false; engine.screen.strength=0.25;
		auto recovered=SDLImageShared::createScaled(base.get(),2,EScalingAlgorithm::NEAREST);
		require(std::memcmp(reference.data(),recovered->surf->pixels,reference.size())==0,"recovered scale changed CPU pixels");
		failConstruct=true;
		require(!SDLImageShared::createScaled(base.get(),2,EScalingAlgorithm::NEAREST) && budget.observe().pendingBytes==0,"construction failure escaped native fallback");
		failConstruct=false; failScale=true;
		require(!base->scaleTo(Point(8,8),nullptr) && budget.observe().pendingBytes==0,"resize failure escaped native fallback");
		failScale=false; emptyScale=true;
		auto empty=base->scaleTo(Point(8,8),nullptr);
		require(empty && !empty->isLoading(),"transparent frame treated as failure");
		emptyScale=false;
		ScalableImageShared owner; owner.locator.layer=EImageBlitMode::WITH_SHADOW; owner.scaled[1].body[0]=base;
		auto shadow=image(0xff223344), overlay=image(0xff667788);
		owner.scaled[1].shadow[0]=shadow; owner.scaled[1].overlay[0]=overlay;
		owner.scaled[2].body[0]=recovered; owner.releaseMemory();
		require(owner.scaled[1].body[0]==base && owner.scaled[1].shadow[0]==shadow && owner.scaled[1].overlay[0]==overlay && !owner.scaled[2].body[0],"native auxiliary layers lost during trim");
		headroom=0; ScalableImageParameters parameters; std::vector<const BaseImage *> layers;
		const auto draw=[&](const auto & layer,const auto &,uint8_t,const auto &){require(layer!=nullptr,"fallback contains missing layer");layers.push_back(layer.get());return true;};
		owner.forEachLayer(2,parameters,true,false,draw,draw);
		require(layers==std::vector<const BaseImage *>{shadow.get(),base.get(),overlay.get()},"denied RGB fallback omitted/reordered a layer");
		headroom=1ull<<30; owner.nextMemoryRetry={}; layers.clear();
		owner.forEachLayer(2,parameters,true,false,draw,draw);
		require(!owner.memoryDrawDeferred && owner.scaled[2].body[0],"optional quality failed to recover");
		auto derived=std::const_pointer_cast<SDLImageShared>(std::dynamic_pointer_cast<const SDLImageShared>(owner.scaled[2].body[0]));
		derived->textureRequired=4096; headroom=0; layers.clear();
		owner.forEachLayer(2,parameters,true,true,draw,draw);
		require(owner.memoryDrawDeferred && layers==std::vector<const BaseImage *>{shadow.get(),base.get(),overlay.get()},"derived texture denial painted partial layers");
		headroom=1ull<<30;
		ScalableImageShared colors; colors.locator.layer=EImageBlitMode::WITH_SHADOW_AND_SELECTION; colors.scaled[1].body[0]=base;
		ScalableImageParameters red,blue; red.player.value=0; blue.player.value=1;
		headroom=0; colors.forEachLayer(2,red,true,false,draw,draw);
		headroom=1ull<<30; colors.nextMemoryRetry={}; layers.clear();
		colors.forEachLayer(2,blue,true,false,draw,draw);
		colors.forEachLayer(2,red,true,false,draw,draw);
		require(colors.scaled[2].playerColored[1] && colors.scaled[2].playerColored[2],"one player recovery stranded another variant");
		headroom=0; colors.effectsPrepared[2]=false; colors.scaled[2].bodyGrayscale[0].reset(); red.effectColorMultiplier.a=128;
		colors.forEachLayer(2,red,true,false,draw,draw);
		headroom=1ull<<30; colors.nextMemoryRetry={};
		colors.forEachLayer(2,blue,true,false,draw,draw);
		colors.forEachLayer(2,red,true,false,draw,draw);
		require(colors.scaled[2].bodyGrayscale[0]!=nullptr,"effect recovery required its setter again");
		engine.render.exactMatch=base;
		for(int attempt=0;attempt<100;++attempt)
		{
			owner.memoryDrawDeferred=false; owner.memoryLoadDeferred=false;
			bool decodedDenied=false;
			std::thread denied([&] { headroomOverride=0; decodedLayers=0; owner.loadOrGenerateImage(EImageBlitMode::OPAQUE,2,PlayerColor{},{}); decodedDenied=decodedLayers!=0; });
			std::thread granted([&] { headroomOverride=1ull<<30; owner.loadOrGenerateImage(EImageBlitMode::OPAQUE,2,PlayerColor{},{}); });
			denied.join(); granted.join();
			require(!decodedDenied && owner.memoryDrawDeferred && owner.memoryLoadDeferred,"concurrent grant erased denial or denied layer reached decoder");
		}
		failedPublicationUsesNativeFallback();
		nativeCompositionPreservesPixels();
		deferredDecoderStopsCandidateSearch();
		failedNativeFlipStaysRetryable();
		nativeGrayscaleIsPreparedFromResource();
		rescaledInstanceRecoversWithoutAnotherScaleTo();
		failedOptionalFileRemainsRetryable();
		parameterPaletteFailureDefersOptionalGeneration();
		pressureSizeMeasurementDoesNotAllocate();
		requiredNativeBodyIsNeverDiscarded();
		failedNativeAuxiliaryFileRecovers();
		std::cout<<"Image memory admission: denial, async lifetime/failure, CPU recovery, native layers passed\n";
	}
	catch(const std::exception & error) {std::cerr<<error.what()<<'\n';return 1;}
}
