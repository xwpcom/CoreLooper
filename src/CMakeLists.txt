AUX_SOURCE_DIRECTORY(. SRC)
AUX_SOURCE_DIRECTORY(arch/linux SRC)
AUX_SOURCE_DIRECTORY(core/base SRC)
AUX_SOURCE_DIRECTORY(core/file SRC)
AUX_SOURCE_DIRECTORY(core/looper SRC)
AUX_SOURCE_DIRECTORY(core/net SRC)
AUX_SOURCE_DIRECTORY(core/string SRC)
AUX_SOURCE_DIRECTORY(core/thread SRC)
AUX_SOURCE_DIRECTORY(core/protocol/ctp SRC)
AUX_SOURCE_DIRECTORY(core/protocol/jcp SRC)
AUX_SOURCE_DIRECTORY(core/protocol/sctp SRC)
AUX_SOURCE_DIRECTORY(core/protocol/ctp/ctp.template SRC)
#AUX_SOURCE_DIRECTORY(arch/linux/wolfssl/wolfssl-3.15.3/wolfcrypt/src SRC)

add_library(corelooper ${SRC})
target_link_libraries(corelooper pthread rt)
#XiongWanPing(qoder) 2026.12.19
#looperimpl.cpp里几个全局诊断计数器用std::atomic<ULONGLONG>,32位目标(mips/arm)上
#8字节原子操作不是LL/SC内联的,要调libatomic的__atomic_load_8/__atomic_store_8/
#__atomic_fetch_add_8,不补这一笔链接直接报undefined reference。
#-Bstatic只把libatomic.a链进来,产物不出现NEEDED libatomic.so.1(设备rootfs里不一定有);
#-Wl,-Bdynamic把模式还原回去,后面-tls等动态库不受影响
if(_CONFIG_INGENIC OR _CONFIG_HI3516)
	target_link_libraries(corelooper "-Wl,-Bstatic -latomic -Wl,-Bdynamic")
endif()
set_target_properties(corelooper PROPERTIES COMPILE_FLAGS "-std=c++11")

#XiongWanPing(qoder) 2026.12.28 sslfilter.cpp可见wolfSSL_UseSNI声明需带HAVE_SNI宏,与wolfssl库侧
#WOLFSSL_SNI=yes口径一致;限hi3516:t21预编libwolfssl.a未必带SNI实现,加宏反而断链
if(_CONFIG_HI3516 AND _ENABLE_WOLFSSL)
	target_compile_definitions(corelooper PRIVATE HAVE_SNI)
endif()

SET(SRC_DIR ${PROJECT_SOURCE_DIR}/src)
SET(INCLUDE_ROOT ${PROJECT_SOURCE_DIR}/include)
SET(INCLUDE_CORE ${INCLUDE_ROOT}/core)
INCLUDE_DIRECTORIES(${SRC_DIR}/../projects/libcorelooper/)
INCLUDE_DIRECTORIES(${INCLUDE_ROOT})
INCLUDE_DIRECTORIES(${INCLUDE_ROOT}/arch/linux)
INCLUDE_DIRECTORIES(${INCLUDE_CORE})
INCLUDE_DIRECTORIES(${INCLUDE_CORE}/core)
INCLUDE_DIRECTORIES(${INCLUDE_CORE}/core/base)
INCLUDE_DIRECTORIES(${INCLUDE_CORE}/core/looper
#INCLUDE_DIRECTORIES(${SRC_DIR}/arch/linux/wolfssl/platforms/include)
#INCLUDE_DIRECTORIES(${SRC_DIR}/arch/linux/wolfssl/port)
#INCLUDE_DIRECTORIES(${SRC_DIR}/arch/linux/wolfssl/wolfssl-3.15.3)

)

install(TARGETS corelooper DESTINATION lib)

#file(GLOB HEADERS "*.h")
#install(FILES ${HEADERS} DESTINATION include/muduo/base)

add_subdirectory(core/base/tests)
add_subdirectory(core/file/tests)
add_subdirectory(core/looper/tests)
