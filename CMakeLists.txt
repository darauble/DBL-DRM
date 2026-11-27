cmake_minimum_required(VERSION 3.18)
project(dbldrm VERSION 1.0.0 DESCRIPTION "DBL-DRM: Digital Radio Mondiale receiver library" LANGUAGES C CXX)

# libdbldrm.so.1: Dream 2.2 (patched), faad2 2.11.2 (DRM_SUPPORT) and the C API of
# include/dbldrm.h in one shared library. Only the dbldrm_* functions are exported.
# Optional: the dbldrm-file tool and the tests (on by default when built on its own).

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(DBLDRM_TOP_LEVEL ON)
else()
    set(DBLDRM_TOP_LEVEL OFF)
endif()
option(DBLDRM_BUILD_TOOLS "Build the dbldrm-file tool" ${DBLDRM_TOP_LEVEL})
option(DBLDRM_BUILD_TESTS "Build the tests (ctest)" ${DBLDRM_TOP_LEVEL})

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(GNUInstallDirs)
find_package(Threads REQUIRED)

set(DREAM ${PROJECT_SOURCE_DIR}/third_party/dream)
set(FAAD2 ${PROJECT_SOURCE_DIR}/third_party/faad2)
set(FDK ${PROJECT_SOURCE_DIR}/third_party/fdk-aac)

# ── faad2, stock, with DRM_SUPPORT ─────────────────────────────────────────
file(GLOB FAAD2_SOURCES ${FAAD2}/libfaad/*.c)
add_library(dbldrm_faad2 OBJECT ${FAAD2_SOURCES})
target_include_directories(dbldrm_faad2 PRIVATE ${FAAD2}/libfaad ${FAAD2}/include)
target_compile_definitions(dbldrm_faad2 PRIVATE
    HAVE_INTTYPES_H=1 HAVE_MEMCPY=1 HAVE_STRING_H=1 HAVE_STRINGS_H=1 HAVE_SYS_STAT_H=1
    HAVE_SYS_TYPES_H=1 HAVE_LRINTF=1 PACKAGE_VERSION="2.11.2" APPLY_DRC DRM_SUPPORT)

# ── Dream ──────────────────────────────────────────────────────────────────
set(DREAM_SOURCES
    AMDemodulation.cpp
    AMSSDemodulation.cpp
    chanest/ChanEstTime.cpp
    chanest/ChannelEstimation.cpp
    chanest/IdealChannelEstimation.cpp
    chanest/TimeLinear.cpp
    chanest/TimeWiener.cpp
    creceivedata.cpp
    ctransmitdata.cpp
    datadecoding/DABMOT.cpp
    datadecoding/DataDecoder.cpp
    datadecoding/DataEncoder.cpp
    datadecoding/epgutil.cpp
    datadecoding/Experiment.cpp
    datadecoding/Journaline.cpp
    datadecoding/journaline/crc_8_16.c
    datadecoding/journaline/dabdgdec_impl.c
    datadecoding/journaline/log.c
    datadecoding/journaline/newsobject.cpp
    datadecoding/journaline/newssvcdec_impl.cpp
    datadecoding/journaline/NML.cpp
    datadecoding/journaline/Splitter.cpp
    datadecoding/MOTSlideShow.cpp
    DataIO.cpp
    drmchannel/ChannelSimulation.cpp
    DrmReceiver.cpp
    DrmSimulation.cpp
    DrmTransmitter.cpp
    FAC/FAC.cpp
    InputResample.cpp
    interleaver/BlockInterleaver.cpp
    interleaver/SymbolInterleaver.cpp
    IQInputFilter.cpp
    matlib/MatlibSigProToolbox.cpp
    matlib/MatlibStdToolbox.cpp
    MDI/AFPacketGenerator.cpp
    MDI/MDIDecode.cpp
    MDI/MDIInBuffer.cpp
    MDI/MDIRSCI.cpp
    MDI/MDITagItemDecoders.cpp
    MDI/MDITagItems.cpp
    MDI/PacketSinkFile.cpp
    MDI/PacketSocket.cpp
    MDI/PacketSourceFile.cpp
    MDI/Pft.cpp
    MDI/RCITagItems.cpp
    MDI/RSCITagItemDecoders.cpp
    MDI/RSISubscriber.cpp
    MDI/TagPacketDecoder.cpp
    MDI/TagPacketDecoderMDI.cpp
    MDI/TagPacketDecoderRSCIControl.cpp
    MDI/TagPacketGenerator.cpp
    mlc/BitInterleaver.cpp
    mlc/ChannelCode.cpp
    mlc/ConvEncoder.cpp
    mlc/EnergyDispersal.cpp
    mlc/Metric.cpp
    mlc/MLC.cpp
    mlc/QAMMapping.cpp
    mlc/TrellisUpdateMMX.cpp
    mlc/TrellisUpdateSSE2.cpp
    mlc/ViterbiDecoder.cpp
    MSCMultiplexer.cpp
    ofdmcellmapping/CellMappingTable.cpp
    ofdmcellmapping/OFDMCellMapping.cpp
    OFDM.cpp
    Parameter.cpp
    PlotManager.cpp
    ReceptLog.cpp
    resample/Resample.cpp
    resample/ResampleFilter.cpp
    Scheduler.cpp
    SDC/SDCReceive.cpp
    SDC/SDCTransmit.cpp
    SDC/audioparam.cpp
    ServiceInformation.cpp
    SimulationParameters.cpp
    sound/audiofilein.cpp
    sourcedecoders/aac_codec.cpp
    sourcedecoders/AudioCodec.cpp
    sourcedecoders/fdk_aac_codec.cpp
    sourcedecoders/AudioSourceDecoder.cpp
    sourcedecoders/AudioSourceEncoder.cpp
    sourcedecoders/null_codec.cpp
    sourcedecoders/opus_codec.cpp
    spectrumanalyser.cpp
    sync/FreqSyncAcq.cpp
    sync/SyncUsingPil.cpp
    sync/TimeSync.cpp
    sync/TimeSyncFilter.cpp
    sync/TimeSyncTrack.cpp
    tables/TableCarMap.cpp
    tables/TableFAC.cpp
    tables/TableStations.cpp
    TextMessage.cpp
    util/CRC.cpp
    util/FileTyper.cpp
    util/LogPrint.cpp
    util/Reassemble.cpp
    util/Settings.cpp
    util/Utilities.cpp
    Version.cpp
    sound/soundnull.cpp
    DrmTransceiver.cpp
    sound/soundinterface.cpp
    sound/selectioninterface.cpp
    MSC/logicalframe.cpp
    MSC/audiosuperframe.cpp
    MSC/aacsuperframe.cpp
    MSC/xheaacsuperframe.cpp
    MSC/frameborderdescription.cpp
    resample/cspectrumresample.cpp
    resample/caudioresample.cpp
    sourcedecoders/reverb.cpp
    sourcedecoders/caudioreverb.cpp
    linux/Pacer.cpp
)
list(TRANSFORM DREAM_SOURCES PREPEND ${DREAM}/src/)

# What Dream's qmake project defines on unix, plus the DBL-DRM build choices:
# the ring-buffer sound shim (src/shim/sdrx_sound.h), faad2 linked in, no AAC
# encoder, xHE-AAC through a libfdk-aac.so.2 loaded at run time, no data files
# written, nothing printed. No Qt, libsndfile, speex, pcap, hamlib, gps or zlib.
set(DREAM_DEFINES
    HAVE_DLFCN_H HAVE_MEMORY_H HAVE_STDINT_H HAVE_STDLIB_H HAVE_STRINGS_H HAVE_STRING_H
    STDC_HEADERS HAVE_INTTYPES_H HAVE_SYS_STAT_H HAVE_SYS_TYPES_H HAVE_UNISTD_H
    USE_SDROXIDE_SOUND USE_FAAD2_LIBRARY SDROXIDE_NO_AAC_ENCODER
    HAVE_LIBFDK_AAC HAVE_USAC SDROXIDE_FDK_DLOPEN SDROXIDE_NO_DATA_FILES SDROXIDE_QUIET
    EXECUTABLE_NAME="dbldrm")
set(DREAM_INCLUDES ${DREAM}/src ${DREAM} ${PROJECT_SOURCE_DIR}/src/shim
    ${FAAD2}/include ${FDK}/include ${PROJECT_SOURCE_DIR}/include)

add_library(dbldrm_dream OBJECT ${DREAM_SOURCES})
target_include_directories(dbldrm_dream PRIVATE ${DREAM_INCLUDES})
target_compile_definitions(dbldrm_dream PRIVATE ${DREAM_DEFINES})
set_source_files_properties(${DREAM_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")

# The FFTW stand-in (sdroxide's), so there is no libfftw3 dependency.
add_library(dbldrm_fft OBJECT src/shim/fftw_compat.c)
target_include_directories(dbldrm_fft PRIVATE src/shim)
target_compile_options(dbldrm_fft PRIVATE -O3)

add_library(dbldrm_api OBJECT src/dbldrm.cpp)
target_include_directories(dbldrm_api PRIVATE ${DREAM_INCLUDES})
target_compile_definitions(dbldrm_api PRIVATE ${DREAM_DEFINES}
    DBLDRM_VERSION_STRING="${PROJECT_VERSION}")

foreach(t dbldrm_faad2 dbldrm_dream dbldrm_fft dbldrm_api)
    set_target_properties(${t} PROPERTIES POSITION_INDEPENDENT_CODE ON
        C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
endforeach()
set_target_properties(dbldrm_dream dbldrm_api PROPERTIES CXX_STANDARD 11 CXX_EXTENSIONS ON)

add_library(dbldrm SHARED
    $<TARGET_OBJECTS:dbldrm_faad2> $<TARGET_OBJECTS:dbldrm_dream>
    $<TARGET_OBJECTS:dbldrm_fft> $<TARGET_OBJECTS:dbldrm_api>)
set_target_properties(dbldrm PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION 1
    LINKER_LANGUAGE CXX)
target_include_directories(dbldrm PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(dbldrm PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
target_link_options(dbldrm PRIVATE -Wl,--no-undefined -Wl,--exclude-libs,ALL
    -Wl,--version-script=${PROJECT_SOURCE_DIR}/src/dbldrm.map)
set_target_properties(dbldrm PROPERTIES LINK_DEPENDS ${PROJECT_SOURCE_DIR}/src/dbldrm.map)

install(TARGETS dbldrm LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(FILES include/dbldrm.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

if(DBLDRM_BUILD_TOOLS)
    add_executable(dbldrm-file apps/dbldrm-file.cpp)
    target_link_libraries(dbldrm-file PRIVATE dbldrm)
    set_target_properties(dbldrm-file PROPERTIES CXX_STANDARD 17)
endif()

if(DBLDRM_BUILD_TESTS)
    enable_testing()
    add_executable(dbldrm-test tests/api_test.cpp)
    target_link_libraries(dbldrm-test PRIVATE dbldrm Threads::Threads)
    set_target_properties(dbldrm-test PROPERTIES CXX_STANDARD 17)
    add_test(NAME api COMMAND dbldrm-test)
endif()
