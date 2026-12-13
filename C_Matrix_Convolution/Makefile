# Problem C: Multi-Threaded Sobel / Laplacian Edge Detection
#   make          build ./sobel
#   make run      benchmark 1..8 threads on a generated 4096 x 4096 image
#   make big      benchmark on an 8192 x 8192 image
#   make test     every thread count must give output identical to 1 thread
#   make clean    remove the binary and generated images

CXX      = g++
CXXFLAGS = -O2 -Wall -Wextra -std=c++17 -pthread

sobel: sobel.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

run: sobel
	./sobel

big: sobel
	./sobel -s 8192x8192

# Odd sizes on purpose: rows do not divide evenly by the thread count, so the
# remainder rows of the last strip are tested too. Tiny images have fewer rows
# than threads. grep -v finds any line where the output was NOT identical.
test: sobel
	@for k in sobel laplacian; do \
	  for s in 1000x999 37x41 5x5; do \
	    ./sobel -s $$s -r 1 -k $$k | grep -E '^  [0-9]' | grep -v identical && exit 1; \
	  done; \
	done; echo "all tests passed"

clean:
	rm -f sobel input.pgm edges.pgm

.PHONY: run big test clean