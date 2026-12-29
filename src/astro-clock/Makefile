CC       ?= gcc
CXX      ?= g++
CFLAGS   ?= -O2 -std=c99 -Wall -Wextra
CXXFLAGS ?= -O2 -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra
EPH_DIR  ?= ../../vendor/ephemera

INCLUDES  = -I$(EPH_DIR)/include -I$(EPH_DIR)/src -I$(EPH_DIR)/data
EPH_SRC   = \
	$(EPH_DIR)/src/time.cpp \
	$(EPH_DIR)/src/frames.cpp \
	$(EPH_DIR)/src/vsop87.cpp \
	$(EPH_DIR)/src/moon.cpp \
	$(EPH_DIR)/src/elp.cpp \
	$(EPH_DIR)/src/pluto.cpp \
	$(EPH_DIR)/src/ephemeris.cpp \
	$(EPH_DIR)/src/correction.cpp \
	$(EPH_DIR)/src/compressed.cpp \
	$(EPH_DIR)/src/houses.cpp \
	$(EPH_DIR)/src/asteroids.cpp \
	$(EPH_DIR)/src/data.cpp \
	$(EPH_DIR)/src/util.cpp \
	$(EPH_DIR)/src/ayanamsa.cpp \
	$(EPH_DIR)/src/search.cpp \
	$(EPH_DIR)/src/phenomena.cpp \
	$(EPH_DIR)/src/stars.cpp \
	$(EPH_DIR)/src/eclipses.cpp \
	$(EPH_DIR)/src/orbits.cpp \
	$(EPH_DIR)/src/uranian.cpp \
	$(EPH_DIR)/src/minor.cpp \
	$(EPH_DIR)/src/horizon.cpp \
	$(EPH_DIR)/src/embedded_none.cpp \
	$(EPH_DIR)/data/delta_t_data.cpp

FEATURES  = -DEPHEMERIS_NO_STARS
BUILD_DIR ?= build
EPH_OBJ   = $(patsubst $(EPH_DIR)/%.cpp,$(BUILD_DIR)/eph/%.o,$(EPH_SRC))
TARGET    = $(BUILD_DIR)/astro-clock

.PHONY: all clean
all: $(TARGET)

$(BUILD_DIR)/eph/%.o: $(EPH_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(FEATURES) $(INCLUDES) -c $< -o $@

$(BUILD_DIR)/astro_clock.o: astro_clock.c font8x8.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I$(EPH_DIR)/include -c $< -o $@

$(TARGET): $(BUILD_DIR)/astro_clock.o $(EPH_OBJ)
	$(CC) $(CFLAGS) $^ -lm -o $@

clean:
	rm -rf $(BUILD_DIR)
