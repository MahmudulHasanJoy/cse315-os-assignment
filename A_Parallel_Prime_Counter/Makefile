# Problem A: Parallel Prime Number Counter
#   make          build ./prime_counter
#   make run      run the assignment example (N = 100000, W = 4), both modes
#   make big      bigger run that shows the load imbalance clearly
#   make error    show the invalid-range (-1) error path
#   make test     check many N / W pairs against the sieve (edge cases too)
#   make clean    remove the binary

CC     = gcc
CFLAGS = -O2 -Wall -Wextra -std=c11

prime_counter: prime_counter.c
	$(CC) $(CFLAGS) -o $@ $<

run: prime_counter
	./prime_counter -n 100000 -w 4

big: prime_counter
	./prime_counter -n 10000000 -w 4 -q

error: prime_counter
	-./prime_counter -n 100000 -w 4 -m static -e

# Every pair must end with "CORRECT" and exit status 0. Includes tiny N with
# more workers than numbers (N = 2, W = 16), where some workers get no slice.
test: prime_counter
	@fail=0; \
	for n in 2 3 7 97 1000 100000 1000000; do \
	  for w in 1 2 3 4 8 16; do \
	    if ./prime_counter -n $$n -w $$w -q | grep -q CORRECT; then :; \
	    else echo "FAIL  N=$$n W=$$w"; fail=1; fi; \
	  done; \
	done; \
	if [ $$fail = 0 ]; then echo "all tests passed"; else exit 1; fi

clean:
	rm -f prime_counter

.PHONY: run big error test clean