# Problem D: Aging-Enabled MLFQ Simulator
#   make          build ./mlfq
#   make run      built-in workload with the full event log
#   make file     workload from workload.txt
#   make test     re-run both workloads and compare with the saved sample outputs
#   make clean    remove the binary

CXX      = g++
CXXFLAGS = -O2 -Wall -Wextra -std=c++17

mlfq: mlfq.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

run: mlfq
	./mlfq -v

file: mlfq
	./mlfq -f workload.txt -v

test: mlfq
	@./mlfq | diff - sample_output_default.txt && echo "default: OK" || echo "default: MISMATCH"
	@./mlfq -f workload.txt | diff - sample_output_workload.txt && echo "workload: OK" || echo "workload: MISMATCH"

clean:
	rm -f mlfq

.PHONY: run file test clean