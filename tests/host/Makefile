# Host tests for the fan's rules (fan_logic.h): no board needed.  make -C tests/host
CXX ?= g++
test: fan_logic_test
	./fan_logic_test
fan_logic_test: fan_logic_test.cpp ../../firmware/fan_controller/fan_logic.h
	$(CXX) -std=c++11 -Wall -Wextra -o $@ fan_logic_test.cpp -lm
clean:
	rm -f fan_logic_test
