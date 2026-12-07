# linear-gpu-lab: build everything, run the checks.
#   make            build all simulators (needs verilator, sdl2; see README)
#   make test       build, download ROMs, run all checks against tests/golden.txt
#   make golden     re-record tests/golden.txt (only after a change you have verified)
#   make site       regenerate the bilingual guide (guide/src -> guide/*.html)
#   make clean      remove build outputs
.PHONY: all tinygpu guide nes fpga-gpu roms site test golden clean

all: tinygpu guide nes fpga-gpu

tinygpu:
	tinygpu-v2/verilator_sim/build.sh

guide:
	for s in 1 2 3 4 5 6; do guide/steps/build.sh step$$s.cpp; done

nes:
	nes/build.sh
	$(CXX) -std=c++17 -O2 -Ines/cpu nes/tests/nestest.cpp -o nes/tests/nestest

fpga-gpu:
	fpga-gpu/build.sh

roms:
	scripts/fetch_roms.sh

site:
	python3 guide/build.py

test: all roms
	tests/run_tests.sh

golden: all roms
	tests/run_tests.sh --update

clean:
	rm -rf tinygpu-v2/verilator_sim/obj_dir guide/steps/obj_* nes/obj_dir fpga-gpu/obj_dir nes/tests/nestest tests/out
