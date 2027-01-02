# Host tests for the fan's rules (fan_logic.h): no board needed.  make -C tests/host
CXX ?= g++
test: fan_logic_test
	./fan_logic_test
fan_logic_test: fan_logic_test.cpp ../../firmware/fan_controller/fan_logic.h
	$(CXX) -std=c++11 -Wall -Wextra -o $@ fan_logic_test.cpp -lm
# Giving a fan another name, against a real broker (needs mosquitto; a few minutes):  make -C tests/host rename
rename:
	python3 rename/rename_test.py
clean:
	rm -f fan_logic_test
