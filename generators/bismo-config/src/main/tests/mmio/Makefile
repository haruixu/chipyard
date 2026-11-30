.DEFAULT_GOAL := spike
CXXFLAGS = -static -O2
VERILATOR_FOLDER_PATH = ../../../../../../sims/verilator/
SIM_PATH = $(VERILATOR_FOLDER_PATH)/simulator-chipyard-BISMOTLRocketConfig
SIM_DEBUG_PATH = $(VERILATOR_FOLDER_PATH)/simulator-chipyard-BISMOTLRocketConfig-debug
BUILD_TOOLS_PATH = ../../../../../../scripts/build-toolchain-extra.sh
PATH_FROM_SIM = ../../generators/BISMO_Chisel_3/src/main/cpp/app

# golden results precomputed on the host; regenerated when the HW dims change
testdata.hpp: gen_testdata.py ../../scala/BISMOConfigs.scala
	python3 gen_testdata.py
sim_compile:
	$(BUILD_TOOLS_PATH)
	riscv64-linux-gnu-g++ $(CXXFLAGS) cpptest.cpp -o cpptest
	$(SIM_PATH) pk ./cpptest

spike-debug-2:
	riscv64-unknown-linux-gnu-g++ $(CXXFLAGS) cpptest.cpp -o cpptest
	spike --dump-dts a pk cpptest

spike: testdata.hpp
	riscv64-linux-gnu-g++ $(CXXFLAGS) main.cpp -o main
	test -d out || mkdir out
	spike pk main 2>&1 | tee out/bismo-spike-log.txt

spike-debug: testdata.hpp
	riscv64-unknown-linux-gnu-g++ $(CXXFLAGS) main.cpp -o main
	spike -d pk main

sim: testdata.hpp
	riscv64-linux-gnu-g++ $(CXXFLAGS) main.cpp -o main
	test -d out || mkdir out
	time $(SIM_PATH) --cycle-count pk ./main 2>&1 | tee out/bismo-log.txt

sim-debug: testdata.hpp
	riscv64-unknown-linux-gnu-g++ $(CXXFLAGS) main.cpp -o main
	test -d out || mkdir out
	time $(SIM_DEBUG_PATH) --vcd=out/bismo-debug.vcd --cycle-count pk ./main 2>&1 | tee out/bismo-debug-log.txt
