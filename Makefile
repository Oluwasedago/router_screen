# PC-side build and tests. No hardware needed: g++ (C++17) and python3 only.
#
#   make test          unit tests + mock router tests + client-vs-mock integration
#   make probe         build tools/native/build/tr064probe
#   make mock          run the mock router on 127.0.0.1:49000 (scenario: normal)

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O1 -g -Wall -Wextra -Werror
LIB      := firmware/lib/tr064/src
NATIVE   := tools/native
BUILD    := $(NATIVE)/build
LIB_SRC  := $(filter-out $(LIB)/tr064_transport_arduino.cpp,$(wildcard $(LIB)/*.cpp))
INC      := -I$(LIB) -I$(NATIVE)

.PHONY: test test-unit test-mock test-integration probe mock clean

test: test-unit test-mock test-integration

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/test_tr064: test/native/test_tr064.cpp $(LIB_SRC) $(wildcard $(LIB)/*.h) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ test/native/test_tr064.cpp $(LIB_SRC)

$(BUILD)/tr064probe: $(NATIVE)/tr064probe.cpp $(NATIVE)/posix_transport.cpp $(LIB_SRC) $(wildcard $(LIB)/*.h) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $(NATIVE)/tr064probe.cpp $(NATIVE)/posix_transport.cpp $(LIB_SRC)

probe: $(BUILD)/tr064probe

test-unit: $(BUILD)/test_tr064
	$(BUILD)/test_tr064

test-mock:
	python3 -m unittest -v tools/mock_router/test_mock_router.py

test-integration: $(BUILD)/tr064probe
	TR064PROBE=$(BUILD)/tr064probe python3 -m unittest -v tools/mock_router/test_integration.py

mock:
	python3 tools/mock_router/mock_router.py --scenario normal

clean:
	rm -rf $(BUILD)
