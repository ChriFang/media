# vidrec —— Linux V4L2 采集 → H.264 编码 → MP4 录制
#
# 依赖（Deepin 20.9 上已验证）：
#   ffmpeg 的 dev 包：libavformat-dev libavcodec-dev libavutil-dev
#                     libswscale-dev libswresample-dev libavdevice-dev
# 不需要 libasound2-dev：音频通过 libavdevice 的 alsa 输入设备采集。
#
# 构建： make            清理： make clean
# 说明： 本机无 cmake，故使用 pkg-config + Makefile。

CXX      ?= g++
CXXSTD   ?= -std=c++17
OPT      ?= -O2 -g
WARN     := -Wall -Wextra -Wno-unused-parameter
PKGS     := libavformat libavcodec libavutil libswscale libswresample libavdevice

PKG_CFLAGS := $(shell pkg-config --cflags $(PKGS))
PKG_LIBS   := $(shell pkg-config --libs   $(PKGS))

CXXFLAGS := $(CXXSTD) $(OPT) $(WARN) $(PKG_CFLAGS)
LDLIBS   := $(PKG_LIBS) -lpthread

SRCS := $(wildcard src/*.cpp)
OBJS := $(patsubst src/%.cpp,build/%.o,$(SRCS))
DEPS := $(OBJS:.o=.d)
TARGET := vidrec

.PHONY: all clean check

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -MMD -MP -c -o $@ $<

# 依赖检查：缺包时给出明确提示，而不是一堆编译错误
check:
	@ok=1; for p in $(PKGS); do \
		if ! pkg-config --exists $$p; then echo "缺少开发包: $$p"; ok=0; fi; \
	done; \
	if [ $$ok -eq 0 ]; then echo "提示: sudo apt install libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev libavdevice-dev"; exit 1; fi; \
	echo "依赖检查通过"

clean:
	rm -rf build $(TARGET)

-include $(DEPS)
