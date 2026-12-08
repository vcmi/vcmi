cmake_minimum_required(VERSION 3.20)
project(VCMISDL3CacheTest LANGUAGES CXX)

find_package(Boost REQUIRED)
set(VCMI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_executable(vcmi-sdl3-cache-test MemoryBudgetedCacheTest.cpp "${VCMI_ROOT}/client/render/ImageLocator.cpp")
target_compile_features(vcmi-sdl3-cache-test PRIVATE cxx_std_20)
target_include_directories(vcmi-sdl3-cache-test PRIVATE
	"${VCMI_ROOT}" "${VCMI_ROOT}/include" "${VCMI_ROOT}/client"
	"${VCMI_ROOT}/clientsdl3" "${VCMI_ROOT}/lib" ${Boost_INCLUDE_DIRS})
# Discard unused locator constructors so this CPU-only test needs no game library or SDL runtime.
if(MSVC)
	target_compile_options(vcmi-sdl3-cache-test PRIVATE /Gy)
	target_link_options(vcmi-sdl3-cache-test PRIVATE /OPT:REF)
else()
	target_compile_options(vcmi-sdl3-cache-test PRIVATE -ffunction-sections -fdata-sections)
	if(APPLE)
		target_link_options(vcmi-sdl3-cache-test PRIVATE -Wl,-dead_strip)
	else()
		target_link_options(vcmi-sdl3-cache-test PRIVATE -Wl,--gc-sections)
	endif()
endif()
enable_testing()
add_test(NAME SDL3MemoryBudgetedCache COMMAND vcmi-sdl3-cache-test)

# Pure CPU regression test for bounded dirty tracking and owned upload snapshots.
add_executable(vcmi-sdl3-screen-damage-test ScreenDamageTest.cpp "${VCMI_ROOT}/lib/Rect.cpp")
target_compile_features(vcmi-sdl3-screen-damage-test PRIVATE cxx_std_20)
target_include_directories(vcmi-sdl3-screen-damage-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include" "${VCMI_ROOT}/lib" ${Boost_INCLUDE_DIRS})
add_test(NAME SDL3ScreenDamage COMMAND vcmi-sdl3-screen-damage-test)

# Compile the production methods verbatim with controlled engine/scheduler dependencies.
# The fixture uses real CPU SDL surfaces; it does not exercise the full renderer or GPU.
function(extract_image_method source begin end output)
	file(READ "${source}" contents)
	string(FIND "${contents}" "${begin}" first)
	if(end STREQUAL "")
		string(LENGTH "${contents}" last)
	else()
		string(FIND "${contents}" "${end}" last)
	endif()
	if(first LESS 0 OR last LESS first)
		message(FATAL_ERROR "Cannot locate production image method: ${begin}")
	endif()
	math(EXPR length "${last} - ${first}")
	string(SUBSTRING "${contents}" ${first} ${length} method)
	file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${output}" "${method}")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
endfunction()
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"std::shared_ptr<SDLImageShared> SDLImageShared::createScaled(" "\nsize_t SDLImageShared::bytesUsed()" ImageScaleWork.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"ScalableImageShared::VariantReadiness ScalableImageShared::variantReadiness(" "\ntemplate<typename DrawScaled" ImageVariantReadiness.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"template<typename DrawScaled, typename DrawNative>" "\nvoid ScalableImageShared::draw(SDL_Surface" ImageFallback.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"void ScalableImageShared::releaseMemory()" "\nsize_t ScalableImageShared::bytesUsed()" ImageRelease.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"std::shared_ptr<const ISharedImage> ScalableImageShared::loadOrGenerateImage(" "\nvoid ScalableImageShared::loadScaledImages(" ImageLayerAdmission.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"std::shared_ptr<const ISharedImage> SDLImageShared::scaleTo(" "\nvoid SDLImageShared::exportBitmap(" ImageResize.inc)
find_package(SDL3 REQUIRED)
find_package(SDL3_mixer REQUIRED)
add_executable(vcmi-sdl3-image-memory-test ImageMemoryAdmissionTest.cpp "${VCMI_ROOT}/lib/memory/MemoryBudget.cpp")
target_compile_features(vcmi-sdl3-image-memory-test PRIVATE cxx_std_20)
target_include_directories(vcmi-sdl3-image-memory-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include" "${VCMI_ROOT}/lib" ${Boost_INCLUDE_DIRS} "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(vcmi-sdl3-image-memory-test PRIVATE SDL3::SDL3)
add_test(NAME SDL3ImageMemoryAdmission COMMAND vcmi-sdl3-image-memory-test)

# Exercise seekable, demand-read music input and verify stopping a track does
# not close its stream until the track input is explicitly detached.
add_executable(vcmi-sdl3-music-stream-test MusicStreamLifecycleTest.cpp)
target_compile_features(vcmi-sdl3-music-stream-test PRIVATE cxx_std_20)
target_compile_definitions(vcmi-sdl3-music-stream-test PRIVATE VCMI_MUSIC_TEST_MP3="${CMAKE_CURRENT_SOURCE_DIR}/testdata/music-stream-seek.mp3")
target_link_libraries(vcmi-sdl3-music-stream-test PRIVATE SDL3::SDL3 SDL3_mixer::SDL3_mixer)
add_test(NAME SDL3MusicStreamLifecycle COMMAND vcmi-sdl3-music-stream-test)

extract_image_method("${VCMI_ROOT}/client/mapView/MapViewCache.h"
	"\tstruct TileChecksum" "\n\tboost::multi_array" MapPlaceholderRetry.inc)
add_executable(vcmi-map-placeholder-retry-test MapPlaceholderRetryTest.cpp)
target_compile_features(vcmi-map-placeholder-retry-test PRIVATE cxx_std_20)
target_include_directories(vcmi-map-placeholder-retry-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include" ${Boost_INCLUDE_DIRS} "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME MapPlaceholderRetry COMMAND vcmi-map-placeholder-retry-test)

find_package(ZLIB REQUIRED)
find_path(DDS_SQUISH_INCLUDE_DIR squish.h REQUIRED)
find_library(DDS_SQUISH_LIBRARY NAMES squish REQUIRED)
add_executable(vcmi-dds-memory-test DdsMemoryAdmissionTest.cpp
	"${VCMI_ROOT}/client/render/hdEdition/DdsFormat.cpp"
	"${VCMI_ROOT}/lib/memory/MemoryBudget.cpp"
	"${VCMI_ROOT}/lib/filesystem/CInputStream.cpp"
	"${VCMI_ROOT}/lib/filesystem/CCompressedStream.cpp")
target_compile_features(vcmi-dds-memory-test PRIVATE cxx_std_20)
target_compile_definitions(vcmi-dds-memory-test PRIVATE VCMI_SDL3)
target_include_directories(vcmi-dds-memory-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include"
	"${VCMI_ROOT}/client" "${VCMI_ROOT}/lib" ${Boost_INCLUDE_DIRS} "${DDS_SQUISH_INCLUDE_DIR}")
target_link_libraries(vcmi-dds-memory-test PRIVATE SDL3::SDL3 ZLIB::ZLIB "${DDS_SQUISH_LIBRARY}")
add_test(NAME DDSMemoryAdmission COMMAND vcmi-dds-memory-test)

set_tests_properties(SDL3MemoryBudgetedCache SDL3ImageMemoryAdmission MapPlaceholderRetry DDSMemoryAdmission
	PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1;ASAN_OPTIONS=halt_on_error=1")

extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDL_Extensions.cpp"
	"SDL_Surface * CSDL_Ext::newSurface(const Point & dimensions)" "\nvoid CSDL_Ext::blitAt(" ShadowNewSurface.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDL_Extensions.cpp"
	"SDL_Surface * CSDL_Ext::verticalFlip(" "\nSDL_Surface * CSDL_Ext::Rotate90(" ShadowFlips.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDL_Extensions.cpp"
	"void applyAffineTransform(" "\nSDL_Surface * CSDL_Ext::drawShadow(" ShadowHelpers.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDL_Extensions.cpp"
	"SDL_Surface * CSDL_Ext::drawShadow(" "\nvoid CSDL_Ext::adjustBrightness(" ShadowDraw.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImageScaler.cpp"
	"SDLImageOptimizer::SDLImageOptimizer(" "\nvoid SDLImageScaler::scaleSurface(" ShadowOptimizer.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"void SDLImageShared::optimizeSurface()" "\nstd::shared_ptr<const ISharedImage> SDLImageShared::scaleInteger(" ShadowOptimizeImage.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"std::shared_ptr<SDLImageShared> SDLImageShared::generateCropped(" "\nstd::shared_ptr<SDLImageShared> SDLImageShared::drawShadow(" ShadowGenerateCropped.inc)
find_package(TBB REQUIRED)
add_executable(vcmi-shadow-memory-test ShadowMemoryOwnershipTest.cpp)
target_compile_features(vcmi-shadow-memory-test PRIVATE cxx_std_20)
target_include_directories(vcmi-shadow-memory-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include" ${Boost_INCLUDE_DIRS} "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(vcmi-shadow-memory-test PRIVATE SDL3::SDL3 TBB::tbb)
add_test(NAME ShadowMemoryOwnership COMMAND vcmi-shadow-memory-test)
set_tests_properties(ShadowMemoryOwnership PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1;ASAN_OPTIONS=halt_on_error=1")

extract_image_method("${VCMI_ROOT}/clientsdl3/render/RenderHandler.cpp"
	"static uint64_t generatedImageAllocationPeak(" "\nvoid RenderHandler::notifyPlaceholderDrawn" ShadowGenerationPeak.inc)
target_sources(vcmi-shadow-memory-test PRIVATE "${VCMI_ROOT}/lib/memory/MemoryBudget.cpp")
target_include_directories(vcmi-shadow-memory-test PRIVATE "${VCMI_ROOT}/lib")

extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"SDLImageShared::SDLImageShared(const CDefFile *" "\nvoid SDLImageShared::scaledDraw(" ImageConstructors.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"void SDLImageShared::savePalette()" "\nvoid SDLImageShared::releaseOwnedSurfaces()" ImageSavePalette.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"void SDLImageShared::releaseOwnedSurfaces()" "\nSDLImageShared::~SDLImageShared()" ImageReleaseOwned.inc)
file(READ "${VCMI_ROOT}/clientsdl3/render/SDLImageLoader.cpp" imageLoaderSource)
string(FIND "${imageLoaderSource}" "SDLImageLoader::SDLImageLoader(" imageLoaderStart)
string(SUBSTRING "${imageLoaderSource}" ${imageLoaderStart} -1 imageLoaderMethods)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ImageLoaderOwnership.inc" "${imageLoaderMethods}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VCMI_ROOT}/clientsdl3/render/SDLImageLoader.cpp")
target_include_directories(vcmi-shadow-memory-test PRIVATE "${VCMI_ROOT}/client")

file(READ "${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp" effectSource)
string(FIND "${effectSource}" "void ScalableImageShared::prepareEffectImage(" effectStart)
string(SUBSTRING "${effectSource}" ${effectStart} -1 effectMethod)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/ImagePrepareEffect.inc" "${effectMethod}")
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"void ScalableImageInstance::setEffectColor(" "\nvoid ScalableImageInstance::playerColored(" ImageSetEffect.inc)

extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"void ScalableImageInstance::scaleTo(" "\nvoid ScalableImageInstance::exportBitmap(" ImageInstanceScale.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"Point ScalableImageInstance::dimensions()" "\nvoid ScalableImageInstance::setAlpha(" ImageInstanceDimensions.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"void ScalableImageInstance::draw(SDL_Surface" "\nbool ScalableImageInstance::drawTexture(" ImageInstanceDraw.inc)

extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"SDLImageShared::SDLImageShared(const ImagePath & filename" "\nvoid SDLImageShared::scaledDraw(" ImageFilenameConstructor.inc)

extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"std::shared_ptr<SDLImageShared> SDLImageShared::drawShadow(" "\nvoid SDLImageShared::setMargins(" ShadowImageAuxMethods.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDL_Extensions.cpp"
	"SDL_Surface* CSDL_Ext::drawOutline(" "\nvoid applyAffineTransform(" ShadowOutline.inc)


# The production queue methods run against controlled owner/destructor dependencies, without a GPU.
extract_image_method("${VCMI_ROOT}/clientsdl3/render/GpuResources.cpp"
	"SDL_Texture * GpuResources::registerTexture(" "" GpuTextureLifecycle.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/GpuResources.cpp"
	"GpuResources & GpuResources::get()" "\nSDL_Texture * GpuResources::acquireUploadTexture(" GpuRendererReset.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"SDL_Texture * SDLImageShared::getTexture(" "\nbool SDLImageShared::scaledDrawTexture(" ImageTextureUpload.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImage.cpp"
	"void SDLImageShared::dropTexture(" "\nuint64_t SDLImageShared::textureBytesRequired(" ImageDropTexture.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/TextTextureCache.cpp"
	"static constexpr size_t cacheSizeLimit" "\nvoid TextTextureCache::traceMemoryUsage()" TextTextureCacheBudget.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/TextTextureCache.cpp"
	"std::shared_ptr<SDLImageShared> TextTextureCache::getImage(" "" TextTextureCacheGetImage.inc)
add_executable(vcmi-gpu-destruction-memory-test GpuDestructionMemoryTest.cpp)
target_compile_features(vcmi-gpu-destruction-memory-test PRIVATE cxx_std_20)
target_include_directories(vcmi-gpu-destruction-memory-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include" "${VCMI_ROOT}/client"
	"${VCMI_ROOT}/clientsdl3" "${VCMI_ROOT}/lib" ${Boost_INCLUDE_DIRS} "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME GpuDestructionMemory COMMAND vcmi-gpu-destruction-memory-test)
set_tests_properties(GpuDestructionMemory PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1;ASAN_OPTIONS=halt_on_error=1")

extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"ScalableImageParameters::ScalableImageParameters(" "\nScalableImageParameters::~ScalableImageParameters()" ImageParametersCtor.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"ScalableImageParameters::~ScalableImageParameters()" "\nvoid ScalableImageParameters::preparePalette(" ImageParametersDtor.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"size_t ScalableImageShared::bytesUsed() const" "\nbool ScalableImageShared::hasLoadingVariants()" ImageBytesUsed.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/ScalableImage.cpp"
	"bool ScalableImageShared::hasLoadingVariants() const" "\nconst SDL_Palette * ScalableImageShared::getPalette()" ImageAnyLoading.inc)

# Real CPU SDL surfaces with the production scaler ownership/cleanup bodies.
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImageScaler.cpp"
	"struct SDLImageScaler::DeferredSurfaces" "" ScalerProductionCleanup.inc)
extract_image_method("${VCMI_ROOT}/clientsdl3/render/SDLImageScaler.cpp"
	"void SDLImageScaler::scaleSurface(" "\nvoid SDLImageScaler::sharpenResult(" ScalerProductionScale.inc)
add_executable(vcmi-scaler-deferred-cleanup-test ScalerDeferredCleanupTest.cpp "${VCMI_ROOT}/client/filters/xBRZ/xbrz.cpp")
target_compile_features(vcmi-scaler-deferred-cleanup-test PRIVATE cxx_std_20)
target_include_directories(vcmi-scaler-deferred-cleanup-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include" ${Boost_INCLUDE_DIRS} "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(vcmi-scaler-deferred-cleanup-test PRIVATE SDL3::SDL3 TBB::tbb)
add_test(NAME ScalerDeferredCleanup COMMAND vcmi-scaler-deferred-cleanup-test)
set_tests_properties(ScalerDeferredCleanup PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1;ASAN_OPTIONS=halt_on_error=1")
