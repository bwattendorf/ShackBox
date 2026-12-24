# Builds tools/js8ref against a JS8Core checkout (MIT) with g++ (no cmake needed):
#   make -C tools/js8ref JS8CORE=/path/to/JS8Core   (then ./js8ref; see ref.cpp)
# A test reference only, never part of the firmware.
JS8CORE ?= ../../../js8core-ref
R := $(JS8CORE)
SRCS := src/version.cpp src/placeholder.cpp src/engine/engine.cpp src/decoder/coherent_costas.cpp \
 src/decoder/full_rate_timing.cpp src/decoder/legacy_decoder.cpp src/decoder/ldpc.cpp \
 src/decoder/soft_likelihood.cpp src/decoder/soft_likelihoods.cpp src/decoder/symbol_tracking.cpp \
 src/decoder/tracked_reference.cpp src/decoder/adaptive_sic.cpp src/decoder/aided_redemodulation.cpp \
 src/dsp/flatten.cpp src/dsp/resampler.cpp src/tx/modulator.cpp src/js8_80/demod_worker.cpp \
 src/js8_80/modem.cpp src/protocol/submode.cpp src/protocol/costas.cpp src/protocol/constants.cpp \
 src/protocol/jsc.cpp src/protocol/jsc_map.cpp src/protocol/varicode_bits.cpp \
 src/protocol/varicode_callsign.cpp src/protocol/varicode_commands.cpp src/protocol/varicode_frames.cpp \
 src/protocol/varicode_support.cpp
OBJS := $(patsubst %.cpp,obj/%.o,$(SRCS))

js8ref: ref.cpp libjs8core.a
	g++ $(CXXFLAGS) ref.cpp libjs8core.a -pthread -o $@
CXXFLAGS := -std=c++20 -O2 -I$(R)/include -I$(R) -I$(R)/vendor -pthread
libjs8core.a: $(OBJS)
	ar rcs $@ $^
obj/src/protocol/jsc_map.o: $(R)/src/protocol/jsc_map.cpp
	@mkdir -p $(dir $@)
	g++ -std=c++20 -O0 -I$(R)/include -I$(R) -c $< -o $@
obj/%.o: $(R)/%.cpp
	@mkdir -p $(dir $@)
	g++ $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf obj libjs8core.a js8ref
