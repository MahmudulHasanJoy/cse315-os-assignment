/*
 * ============================================================================
 * Problem A: Parallel Prime Number Counter
 * CSE315 / CSC413 Design of Operating Systems, Programming Assignment Autumn 2026
 * Adapted for Kali Linux (VMware) by student
 * ============================================================================
 *
 * WHAT THIS PROGRAM DOES
 * ----------------------
 * It counts how many prime numbers exist in [0, N]. The work is shared between
 * W child processes created with fork(). The parent (the "master") never counts
 * primes itself; it only hands out ranges and adds up the answers.
 *
 * Two ways of handing out work are implemented, so we can compare them:
 *
 * 1. STATIC partitioning (the core task)
 * [0, N] is cut into W equal slices. Child i gets slice i, once.
 * Problem: testing a big number for primality takes longer than testing a
 * small one (trial division goes up to sqrt(n)). So the child with the
 * LAST slice (the biggest numbers) works the longest while the others sit
 * idle. This is called LOAD IMBALANCE.
 *
 * 2. DYNAMIC master-worker task pool (the enhancement)
 * [0, N] is cut into many small batches (default 500 numbers each).
 * Every child first gets one batch. Whenever a child sends back a result,
 * the parent immediately gives THAT child the next batch. Fast children
 * simply take more batches, so all children finish at about the same time.
 *
 * HOW PARENT AND CHILDREN TALK (inter-process communication with pipes)
 * ---------------------------------------------------------------------
 * A pipe is a one-way byte channel inside the kernel: pipe(fd) gives
 * fd[0] (read end) and fd[1] (write end).
 *
 * parent --task_pipe[0]--> child 0 (one task pipe PER child,
 * parent --task_pipe[1]--> child 1 so the parent can choose
 * ... exactly who gets a batch)
 *
 * child 0 --\
 * child 1 ---+--result_pipe--> parent (ONE shared result pipe)
 * ... --/
 *
 * Why one shared result pipe is safe: POSIX guarantees that a write() of at
 * most PIPE_BUF bytes (4096 on Linux) to a pipe is ATOMIC, so messages from
 * different children never get mixed together. Our result message is only
 * 40 bytes. Each message also carries the worker number, so the parent knows
 * who answered and who should get the next batch.
 *
 * How a child knows it should stop: when the parent has no more work for a
 * child, it close()s that child's task pipe write end. The child's next read()
 * then returns 0 (end-of-file) and the child exits. No special "stop" message
 * is needed.
 *
 * ERROR REPORTING
 * ---------------
 * If a child receives an invalid range (start > end, or start < 0) it does
 * not count anything and sends back count = -1. The parent sees -1, prints an
 * error and flags the run. Use option -e to inject one invalid range on
 * purpose and see this path work.
 *
 * BUILD / RUN
 * -----------
 * make
 * ./prime_counter (asks for N and W, runs both modes)
 * ./prime_counter -n 100000 -w 4 (same, without asking)
 * ./prime_counter -n 5000000 -w 4 -m dynamic -b 500
 * ./prime_counter -n 100000 -w 4 -e (inject an invalid range)
 *
 * OPTIONS
 * -n N upper bound (count primes in [0, N])
 * -w W number of worker (child) processes, 1..64
 * -m MODE static | dynamic | both (default: both)
 * -b SIZE batch size for dynamic mode (default 500)
 * -e error test: also send one invalid range to worker 0
 * -q quiet: do not print every dynamic batch
 * ============================================================================
 */

#define _POSIX_C_SOURCE 200809L /* for clock_gettime() and getopt() */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_WORKERS 64
#define DEFAULT_BATCH 500
#define VERIFY_LIMIT 200000000LL /* only run the sieve check up to this N */

/* ---------------------------------------------------------------------------
 * Messages that travel through the pipes.
 * They are plain structs written and read as raw bytes. This works because
 * parent and child are the same program on the same machine (same layout).
 * ------------------------------------------------------------------------- */

/* parent -> child: "count the primes in [start, end]" */
typedef struct {
 long long start;
 long long end;
} task_msg;

/* child -> parent: "worker X counted primes in [start, end] in <busy_ms>" */
typedef struct {
 int worker; /* which child sent this (0..W-1) */
 long long start; /* the range is echoed back so the parent can report */
 long long end; /* exactly which range failed, if it failed */
 long long count; /* number of primes, or -1 if the range was invalid */
 double busy_ms; /* time the child spent on this task (for statistics) */
} result_msg;

/* Per-worker statistics that the parent collects. */
typedef struct {
 pid_t pid;
 int tasks; /* how many ranges this worker processed */
 long long numbers; /* how many integers it checked */
 long long primes; /* how many primes it found */
 double busy_ms; /* total time it spent computing */
} worker_stats;

static int quiet = 0; /* -q: do not print every batch in dynamic mode */

/* ---------------------------------------------------------------------------
 * Small helpers
 * ------------------------------------------------------------------------- */

/* Current time in milliseconds from a clock that never jumps backwards. */
static double now_ms(void)
{
 struct timespec ts;
 clock_gettime(CLOCK_MONOTONIC, &ts);
 return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

/*
 * read() and write() on a pipe may move FEWER bytes than asked (for example if
 * a signal arrives). These two loops keep going until the whole message has
 * been moved, so a struct is never cut in half.
 * read_full returns: 1 = got a full message, 0 = end-of-file, -1 = error.
 */
static int read_full(int fd, void *buf, size_t len)
{
 size_t done = 0;
 while (done < len) {
 ssize_t r = read(fd, (char *)buf + done, len - done);
 if (r == 0) return 0; /* writer closed: EOF */
 if (r < 0) {
 if (errno == EINTR) continue; /* interrupted: retry */
 return -1;
 }
 done += (size_t)r;
 }
 return 1;
}

static int write_full(int fd, const void *buf, size_t len)
{
 size_t done = 0;
 while (done < len) {
 ssize_t w = write(fd, (const char *)buf + done, len - done);
 if (w < 0) {
 if (errno == EINTR) continue;
 return -1;
 }
 done += (size_t)w;
 }
 return 0;
}

static void die(const char *what)
{
 perror(what);
 exit(EXIT_FAILURE);
}

/*
 * Read one result for the parent. End-of-file here means every child has
 * closed its end of the result pipe while we still expected an answer, so a
 * worker must have died (crashed or was killed) before sending its result.
 */
static void read_result(int fd, result_msg *r)
{
 int st = read_full(fd, r, sizeof *r);
 if (st == 1) return;
 if (st == 0) {
 fprintf(stderr, "ERROR: a worker process died before sending its result\n");
 exit(EXIT_FAILURE);
 }
 die("parent read");
}

/* ---------------------------------------------------------------------------
 * The actual math: is n prime? (trial division)
 *
 * - 0 and 1 are not prime; 2 and 3 are.
 * - Multiples of 2 or 3 are not prime.
 * - Every other prime has the form 6k-1 or 6k+1, so we only try those
 * divisors, and only up to sqrt(n) (if n = a*b, one of a or b is <= sqrt(n)).
 *
 * The cost grows with sqrt(n). That is exactly why big numbers are slower and
 * why static partitioning gives the last worker the hardest job.
 * ------------------------------------------------------------------------- */
static int is_prime(long long n)
{
 if (n < 2) return 0;
 if (n < 4) return 1; /* 2 and 3 */
 if (n % 2 == 0 || n % 3 == 0) return 0;
 for (long long d = 5; d * d <= n; d += 6)
 if (n % d == 0 || n % (d + 2) == 0) return 0;
 return 1;
}

/* Count primes in [start, end]; return -1 if the range is invalid. */
static long long count_primes(long long start, long long end)
{
 if (start < 0 || start > end) return -1; /* error rule from the assignment */
 long long c = 0;
 for (long long n = start; n <= end; n++)
 c += is_prime(n);
 return c;
}

/* ---------------------------------------------------------------------------
 * CHILD PROCESS
 * Loop: read a task -> count -> send the result. Stop at end-of-file.
 * The same child code is used for both static and dynamic mode; the only
 * difference is how many tasks the parent decides to send.
 * ------------------------------------------------------------------------- */
static void child_main(int id, int task_fd, int result_fd)
{
 task_msg t;
 int r;
 while ((r = read_full(task_fd, &t, sizeof t)) == 1) {
 double t0 = now_ms();
 result_msg res;
 res.worker = id;
 res.start = t.start;
 res.end = t.end;
 res.count = count_primes(t.start, t.end); /* -1 if invalid */
 res.busy_ms = now_ms() - t0;
 if (write_full(result_fd, &res, sizeof res) < 0) die("child write");
 }
 if (r < 0) die("child read");
 /* EOF: the parent closed our task pipe, so there is no more work. */
 close(task_fd);
 close(result_fd);
 _exit(0); /* _exit, not exit: do not flush stdio buffers copied from the parent */
}

/* ---------------------------------------------------------------------------
 * Process and pipe set-up, shared by both modes.
 * ------------------------------------------------------------------------- */
typedef struct {
 int W;
 int task_fd[MAX_WORKERS]; /* parent's write end of each task pipe */
 int open[MAX_WORKERS]; /* 1 while that task pipe is still open */
 int result_fd; /* parent's read end of the result pipe */
 worker_stats st[MAX_WORKERS];
} pool;

static void start_workers(pool *p, int W)
{
 int task_pipe[MAX_WORKERS][2];
 int result_pipe[2];

 memset(p, 0, sizeof *p);
 p->W = W;

 /* Create ALL pipes first, then fork. */
 if (pipe(result_pipe) < 0) die("pipe");
 for (int i = 0; i < W; i++)
 if (pipe(task_pipe[i]) < 0) die("pipe");

 fflush(stdout); /* empty the stdout buffer so the children do not print it again */

 for (int i = 0; i < W; i++) {
 pid_t pid = fork();
 if (pid < 0) die("fork");

 if (pid == 0) {
 /*
 * CHILD i. A forked child gets a copy of EVERY file descriptor the
 * parent had. We must close the ones we do not use. This is very
 * important: if child 3 kept the WRITE end of child 0's task pipe
 * open, child 0 would never see end-of-file, and the program would
 * hang forever at the end.
 */
 for (int j = 0; j < W; j++) {
 close(task_pipe[j][1]); /* only the parent writes tasks */
 if (j != i) close(task_pipe[j][0]); /* only read OUR task pipe */
 }
 close(result_pipe[0]); /* children only write results */
 child_main(i, task_pipe[i][0], result_pipe[1]); /* never returns */
 }

 /* PARENT: remember the child */
 p->st[i].pid = pid;
 }

 /* PARENT closes the ends it does not use. */
 for (int i = 0; i < W; i++) {
 close(task_pipe[i][0]); /* parent never reads task pipes */
 p->task_fd[i] = task_pipe[i][1];
 p->open[i] = 1;
 }
 /*
 * The parent must close its copy of the result WRITE end. Otherwise read()
 * on the result pipe could never return end-of-file, because the parent
 * itself holds a write end open.
 */
 close(result_pipe[1]);
 p->result_fd = result_pipe[0]; /* parent reads results here */
}

/*
 * Send one range to worker i through that worker's task pipe.
 */
static void send_task(pool *p, int i, long long start, long long end)
{
 task_msg t;
 t.start = start;
 t.end = end;
 if (write_full(p->task_fd[i], &t, sizeof t) < 0) die("parent write task");
}

/* Mark worker i as finished: close its task pipe so it sees EOF. */
static void retire_worker(pool *p, int i)
{
 if (!p->open[i]) return;
 close(p->task_fd[i]);
 p->open[i] = 0;
}

/*
 * Incorporate one result message into the running totals and per-worker stats.
 * Returns 1 if the result was an error (-1 count), else 0.
 */
static int take_result(pool *p, const result_msg *r, long long *total)
{
 int w = r->worker;
 p->st[w].tasks++;
 p->st[w].numbers += r->end - r->start + 1;
 p->st[w].busy_ms += r->busy_ms;

 if (r->count < 0) {
 fprintf(stderr, "ERROR: worker %d reported invalid range [%lld, %lld]\n",
 w, r->start, r->end);
 return 1;
 }
 p->st[w].primes += r->count;
 *total += r->count;
 return 0;
}

static void reap_workers(pool *p)
{
 for (int i = 0; i < p->W; i++) {
 int status;
 waitpid(p->st[i].pid, &status, 0);
 }
}

static void print_stats(const pool *p, double wall_ms)
{
 printf("\nPer-worker statistics:\n");
 printf(" %-8s %6s %12s %10s %10s\n",
 "worker", "tasks", "numbers", "primes", "busy_ms");
 for (int i = 0; i < p->W; i++) {
 const worker_stats *s = &p->st[i];
 printf(" %-8d %6d %12lld %10lld %10.1f\n",
 i, s->tasks, s->numbers, s->primes, s->busy_ms);
 }
 printf(" Wall-clock time: %.1f ms\n", wall_ms);
}

/* ---------------------------------------------------------------------------
 * STATIC MODE
 * Each worker gets exactly one slice of [0, N].
 * ------------------------------------------------------------------------- */
static long long run_static(long long N, int W, int inject_error,
 int *errors, double *wall)
{
 double t0 = now_ms();
 pool p;
 start_workers(&p, W);

 long long slice = N / W;
 long long start = 0;
 for (int i = 0; i < W; i++) {
 long long end = (i == W - 1) ? N : start + slice - 1;
 send_task(&p, i, start, end);
 start = end + 1;
 }

 long long total = 0;
 int outstanding = W;
 if (inject_error) {
 send_task(&p, 0, 500, 100);
 outstanding++;
 }

 for (int i = 0; i < outstanding; i++) {
 result_msg r;
 read_result(p.result_fd, &r);
 *errors += take_result(&p, &r, &total);
 }

 for (int i = 0; i < W; i++) retire_worker(&p, i);
 reap_workers(&p);
 *wall = now_ms() - t0;
 print_stats(&p, *wall);
 return total;
}

/* ---------------------------------------------------------------------------
 * DYNAMIC MODE
 * Fixed-size batches are handed out to whichever worker finishes first.
 * ------------------------------------------------------------------------- */
static long long run_dynamic(long long N, int W, long long batch,
 int inject_error, int *errors, double *wall)
{
 double t0 = now_ms();
 pool p;
 start_workers(&p, W);

 long long next = 0;
 long long total = 0;
 int outstanding = 0;

 if (inject_error) {
 send_task(&p, 0, 500, 100);
 outstanding++;
 }

 /* Hand out the first batch to every worker. */
 for (int i = 0; i < W; i++) {
 if (next > N) { retire_worker(&p, i); continue; } /* fewer batches than workers */
 long long end = next + batch - 1 > N ? N : next + batch - 1;
 send_task(&p, i, next, end);
 next = end + 1;
 outstanding++;
 }

 while (outstanding > 0) {
 result_msg r;
 read_result(p.result_fd, &r);
 outstanding--;
 *errors += take_result(&p, &r, &total);

 int w = r.worker;
 if (next <= N) {
 long long end = next + batch - 1 > N ? N : next + batch - 1;
 if (!quiet)
 printf(" worker %d finished [%lld, %lld] (%lld primes) -> gets [%lld, %lld]\n",
 w, r.start, r.end, r.count, next, end);
 send_task(&p, w, next, end);
 next = end + 1;
 outstanding++;
 } else {
 retire_worker(&p, w); /* pool is empty: let this worker exit */
 }
 }

 reap_workers(&p);
 *wall = now_ms() - t0;
 print_stats(&p, *wall);
 return total;
}

/* ---------------------------------------------------------------------------
 * Independent check: Sieve of Eratosthenes in a single process.
 * Used only to prove the parallel answer is correct.
 * ------------------------------------------------------------------------- */
static long long sieve_count(long long N)
{
 if (N < 2) return 0;
 char *composite = calloc((size_t)N + 1, 1);
 if (!composite) return -1;
 long long c = 0;
 for (long long i = 2; i <= N; i++) {
 if (composite[i]) continue;
 c++;
 for (long long j = i * i; j <= N; j += i) composite[j] = 1;
 }
 free(composite);
 return c;
}

static void usage(const char *prog)
{
 fprintf(stderr,
 "usage: %s [-n N] [-w W] [-m static|dynamic|both] [-b batch] [-e] [-q]\n"
 " without -n / -w the program asks for them\n", prog);
 exit(EXIT_FAILURE);
}

int main(int argc, char *argv[])
{
 long long N = -1, batch = DEFAULT_BATCH;
 int W = -1, inject_error = 0;
 const char *mode = "both";
 int opt;

 while ((opt = getopt(argc, argv, "n:w:m:b:eqh")) != -1) {
 switch (opt) {
 case 'n': N = atoll(optarg); break;
 case 'w': W = atoi(optarg); break;
 case 'm': mode = optarg; break;
 case 'b': batch = atoll(optarg); break;
 case 'e': inject_error = 1; break;
 case 'q': quiet = 1; break;
 default: usage(argv[0]);
 }
 }

 /* The assignment says the USER inputs N and W, so ask if not given. */
 if (N < 0) {
 printf("Enter upper bound N (e.g. 100000): ");
 if (scanf("%lld", &N) != 1) usage(argv[0]);
 }
 if (W < 0) {
 printf("Enter number of worker processes W (e.g. 4): ");
 if (scanf("%d", &W) != 1) usage(argv[0]);
 }

 /* Validate input before creating any process. */
 if (N < 2) { fprintf(stderr, "N must be >= 2\n"); return 1; }
 if (W < 1 || W > MAX_WORKERS) { fprintf(stderr, "W must be 1..%d\n", MAX_WORKERS); return 1; }
 if (batch < 1) { fprintf(stderr, "batch must be >= 1\n"); return 1; }
 int do_static = !strcmp(mode, "static") || !strcmp(mode, "both");
 int do_dynamic = !strcmp(mode, "dynamic") || !strcmp(mode, "both");
 if (!do_static && !do_dynamic) usage(argv[0]);
 if (do_static && do_dynamic && N / batch > 200) quiet = 1; /* keep output readable */

 printf("Parent process pid %d: counting primes in [0, %lld] with %d workers\n",
 (int)getpid(), N, W);

 int errors = 0;
 long long static_total = -1, dynamic_total = -1;
 double static_ms = 0, dynamic_ms = 0;

 if (do_static) static_total = run_static(N, W, inject_error, &errors, &static_ms);
 if (do_dynamic) dynamic_total = run_dynamic(N, W, batch, inject_error, &errors, &dynamic_ms);

 /* ---- summary ---- */
 printf("\n=== RESULT ===\n");
 long long expect = N <= VERIFY_LIMIT ? sieve_count(N) : -1;
 if (do_static) {
 printf(" static : %lld primes ", static_total);
 if (expect >= 0) printf("(sieve says %lld) %s\n", expect,
 static_total == expect ? "CORRECT" : "MISMATCH!");
 else printf("\n");
 }
 if (do_dynamic) {
 printf(" dynamic: %lld primes ", dynamic_total);
 if (expect >= 0) printf("(sieve says %lld) %s\n", expect,
 dynamic_total == expect ? "CORRECT" : "MISMATCH!");
 else printf("\n");
 }
 if (do_static && do_dynamic && static_total != dynamic_total)
 printf(" WARNING: static and dynamic totals differ!\n");

 if (errors) {
 printf(" %d error(s) detected.\n", errors);
 return 1;
 }
 return 0;
}