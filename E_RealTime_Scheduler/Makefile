# Problem E: Real-Time Scheduler (RM / EDF + Polling Server)
#   make          build ./rtsched
#   make run      default task set, RM and EDF, with the full event log
#   make fails    task set where RM misses deadlines but EDF does not
#   make test     re-run both task sets
#   make clean    remove the binary

CXX      = g++
CXXFLAGS = -O2 -Wall -Wextra -std=c++17

rtsched: rtsched.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

run: rtsched
	./rtsched

fails: rtsched
	./rtsched -f tasks_rm_fails.txt

test: rtsched
	@./rtsched > /dev/null && echo "default: OK" || echo "default: FAILED"
	@./rtsched -f tasks_rm_fails.txt > /dev/null && echo "rm_fails: OK" || echo "rm_fails: FAILED"

clean:
	rm -f rtsched

.PHONY: run fails test clean