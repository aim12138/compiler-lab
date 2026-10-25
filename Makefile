# Build script for the SysY compiler (Lv1).
#
# The judge may pass BUILD_DIR / LIB_DIR / INC_DIR as make variables; we honour
# BUILD_DIR but need no external library, so the compiler builds with nothing
# but a C++17 toolchain.
#
#   make          # build $(BUILD_DIR)/compiler and ./compiler
#   make clean    # remove build artefacts

BUILD_DIR ?= build

# GNU make predefines CXX=g++, which may not exist on the judge image (it ships
# clang++ only), so pick a compiler that is actually present unless the caller
# overrides CXX explicitly.
ifeq ($(origin CXX),default)
CXX := $(shell command -v clang++ 2>/dev/null || command -v g++ 2>/dev/null || command -v c++)
endif

CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra

SRCS := $(wildcard src/*.cpp)
TARGET := $(BUILD_DIR)/compiler

.PHONY: all clean

all: $(TARGET) localcopy

$(TARGET): $(SRCS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -o $@ $(SRCS)

# Some judge harnesses invoke ./compiler from the repository root, others use
# $(BUILD_DIR)/compiler.  Provide both.
localcopy: $(TARGET)
	@if [ "$(abspath $(BUILD_DIR))" != "$(CURDIR)" ]; then cp -f $(TARGET) ./compiler; fi

clean:
	rm -rf $(BUILD_DIR) ./compiler
