/*
 * ============================================================================
 * Problem E: Real-Time Periodic & Aperiodic Task Scheduler
 * (Rate Monotonic / Earliest Deadline First + Polling Server)
 * CSE315 / CSC413 Design of Operating Systems, Programming Assignment Autumn 2026
 * Adapted for Kali Linux (VMware) by student
 * ============================================================================
 *
 * WHAT THIS PROGRAM DOES
 * ----------------------
 * 1. Reads a set of PERIODIC hard real-time tasks. Each task i has
 * Ci = worst-case execution time Ti = period Di = relative deadline (= Ti if omitted)
 * Every Ti time units the task releases a new JOB that needs Ci units of
 * CPU and must finish before (release time + Di).
 * 2. Adds a POLLING SERVER task (Ts = 10, Cs = 2) that serves APERIODIC jobs
 * (jobs that arrive at random times, like interrupts).
 * 3. SCHEDULABILITY TEST before simulating:
 * U = sum(Ci / Ti) (server included: Cs / Ts)
 * RM (Liu & Layland): U <= n * (2^(1/n) - 1) -> guaranteed schedulable
 * EDF: U <= 1 -> schedulable (when Di = Ti)
 * The Liu & Layland bound is only SUFFICIENT: if U is above it, RM may still
 * work. So we also run the exact Response Time Analysis (RTA) for RM.
 * 4. SIMULATES one hyper-period (LCM of all periods) with RM and/or EDF and
 * logs every context switch, server invocation and deadline miss with the
 * exact time.
 *
 * THE TWO ALGORITHMS
 * ------------------
 * Rate Monotonic (RM), static priority: the shorter the period, the higher
 * the priority. Priorities are fixed before the system starts.
 *
 * Earliest Deadline First (EDF), dynamic priority: at every moment, the job
 * whose ABSOLUTE deadline (release + Di) is closest runs first. Priorities
 * change as jobs are released.
 *
 * Both are PREEMPTIVE: at every time unit the scheduler re-checks and a more
 * urgent job takes the CPU at once.
 *
 * POLLING SERVER
 * --------------
 * The server is scheduled exactly like a periodic task with C = Cs = 2 and
 * T = Ts = 10 (under RM it gets the priority of period 10; under EDF its
 * deadline is the end of its current period). At the start of every period
 * its BUDGET is refilled to Cs. When the server is scheduled:
 * - if aperiodic jobs are waiting, it runs them (FIFO), using 1 unit of
 * budget per time unit, until the budget or the queue is empty;
 * - if NO aperiodic job is waiting, it immediately gives up ("suspends")
 * its remaining budget until the next period. An aperiodic job that
 * arrives a moment later must wait for the next period. This is what
 * makes it a POLLING server.
 *
 * DEADLINE MISS POLICY
 * --------------------
 * If a periodic job is not finished at its absolute deadline, the miss is
 * logged and the late job is dropped (hard real-time: a late result is a
 * failure), so it does not delay the following jobs.
 *
 * BUILD / RUN
 * -----------
 * make
 * ./rtsched default task set, RM and EDF
 * ./rtsched -f tasks_rm_fails.txt task set where RM misses but EDF does not
 * ./rtsched -a edf only EDF
 * ./rtsched -j 8 -s 7 8 random aperiodic jobs, random seed 7
 * ./rtsched -q no per-event log, only summary + timeline
 *
 * OPTIONS
 * -f FILE task file (see tasks_default.txt for the format)
 * -a ALG rm | edf | both (default both)
 * -j N number of random aperiodic jobs (default 5; 0 = none)
 * -s SEED random seed for the aperiodic jobs (default 2026)
 * -n no polling server
 * -q quiet: do not print the event log
 *
 * Task file format, one item per line (# = comment):
 * P [D] periodic task
 * A fixed aperiodic job (then no random jobs are made)
 * ============================================================================
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

constexpr int SERVER_PERIOD = 10; // Ts
constexpr int SERVER_BUDGET = 2; // Cs

enum class Alg { RM, EDF };

/* A periodic task (the polling server is also stored as one, with is_server = true). */
struct Task {
 std::string name;
 int C = 0, T = 0, D = 0;
 bool is_server = false;

 // state of the current job (only one job per task is alive, because D <= T)
 bool active = false; // a job is released and not finished/dropped
 int remaining = 0; // CPU time still needed (for the server: remaining budget)
 int release = 0; // release time of the current job
 int deadline = 0; // absolute deadline of the current job

 // statistics
 int released = 0, completed = 0, missed = 0, worst_response = 0;
};

/* An aperiodic job (served only by the polling server). */
struct Aperiodic {
 std::string name;
 int arrival = 0, C = 0, remaining = 0;
 int start = -1, finish = -1;
};

static bool quiet = false;

static void log_ev(int t, const std::string &s)
{
 if (!quiet) std::printf(" t=%3d %s\n", t, s.c_str());
}

/* ===========================================================================
 * Schedulability analysis (done BEFORE the simulation)
 * =========================================================================== */
static void analyse(const std::vector<Task> &tasks)
{
 int n = (int)tasks.size();
 double U = 0;
 std::printf("Task set (C = execution time, T = period, D = relative deadline):\n");
 std::printf(" %-8s %4s %4s %4s %8s\n", "task", "C", "T", "D", "C/T");
 for (const Task &t : tasks) {
 double u = (double)t.C / t.T;
 U += u;
 std::printf(" %-8s %4d %4d %4d %8.4f%s\n", t.name.c_str(), t.C, t.T, t.D, u,
 t.is_server ? " (polling server)" : "");
 }
 double rm_bound = n * (std::pow(2.0, 1.0 / n) - 1.0);

 std::printf("\nSchedulability test (n = %d tasks):\n", n);
 std::printf(" Total utilization U = sum(Ci/Ti) = %.4f\n", U);
 std::printf(" RM Liu & Layland bound n(2^(1/n) - 1) = %.4f -> ", rm_bound);
 if (U <= rm_bound) std::printf("U <= bound: RM schedulable (guaranteed)\n");
 else if (U <= 1.0) std::printf("U > bound: test INCONCLUSIVE (bound is only sufficient)\n");
 else std::printf("U > 1: NOT schedulable by any algorithm\n");
 std::printf(" EDF bound U <= 1.0 -> %s\n",
 U <= 1.0 + 1e-9 ? "schedulable" : "NOT schedulable (U > 1)");

 /*
 * Exact RM test: Response Time Analysis.
 * Tasks sorted by RM priority (shorter period first). The worst-case
 * response time of task i is the smallest R that solves
 * R = Ci + sum over higher-priority j of ceil(R / Tj) * Cj
 * (its own work plus all the preemptions by higher-priority jobs released
 * while it waits). Start with R = Ci and repeat until R stops changing.
 * Task i is schedulable if R <= Di.
 */
 std::vector<Task> s = tasks;
 std::stable_sort(s.begin(), s.end(), [](const Task &a, const Task &b) { return a.T < b.T; });
 bool all_ok = true;
 std::printf("\n RM exact test (Response Time Analysis), highest priority first:\n");
 for (size_t i = 0; i < s.size(); i++) {
 int R = s[i].C, prev = -1;
 while (R != prev && R <= s[i].D) {
 prev = R;
 R = s[i].C;
 for (size_t j = 0; j < i; j++)
 R += (int)std::ceil((double)prev / s[j].T) * s[j].C;
 }
 bool ok = R <= s[i].D;
 all_ok = all_ok && ok;
 if (ok) std::printf(" %-8s R = %3d <= D = %3d ok\n", s[i].name.c_str(), R, s[i].D);
 else std::printf(" %-8s R > D = %3d MISSES\n", s[i].name.c_str(), s[i].D);
 }
 std::printf(" -> RM is %s for this task set\n", all_ok ? "SCHEDULABLE" : "NOT schedulable");
}

/* ===========================================================================
 * The simulator
 * =========================================================================== */
struct Result { int misses = 0; int switches = 0; int server_runs = 0; };

class Simulator {
public:
 Simulator(std::vector<Task> t, std::vector<Aperiodic> a, Alg alg)
 : tasks(std::move(t)), aper(std::move(a)), alg(alg) {}

 Result run(int H)
 {
 Result res;
 int prev = -2; // who ran in the previous tick (-1 = idle)
 timeline.assign(tasks.size(), std::string(H, '.'));
 std::string idle_line(H, ' ');

 for (int t = 0; t <= H; t++) {
 // ---- 1. deadline check (before new releases; D <= T) ----
 for (Task &k : tasks) {
 if (k.is_server || !k.active || t < k.deadline) continue;
 k.missed++;
 res.misses++;
 k.active = false; // drop the late job
 std::printf(" t=%3d *** DEADLINE MISS: %s job released at %d (deadline %d), "
 "%d unit(s) not done\n", t, k.name.c_str(), k.release, k.deadline, k.remaining);
 }
 if (t == H) break; // only the deadline check at the very end

 // ---- 2. releases ----
 for (Task &k : tasks) {
 if (t % k.T != 0) continue;
 k.active = true;
 k.remaining = k.C; // server: budget refilled to Cs
 k.release = t;
 k.deadline = t + k.D;
 k.released++;
 if (k.is_server) log_ev(t, k.name + " period starts: budget refilled to " + std::to_string(k.C));
 else log_ev(t, "release " + k.name + " (C=" + std::to_string(k.C) +
 ", deadline " + std::to_string(k.deadline) + ")");
 }

 // ---- 3. aperiodic arrivals ----
 for (size_t i = 0; i < aper.size(); i++) {
 if (aper[i].arrival == t) {
 ap_queue.push_back((int)i);
 log_ev(t, "aperiodic " + aper[i].name + " arrives (C=" + std::to_string(aper[i].C) + ")");
 }
 }

 // ---- 4. pick the highest-priority ready job ----
 int run = pick(t, res);

 // ---- 5. context switch log ----
 if (run != prev) {
 if (prev != -2) res.switches++;
 std::string from = prev < 0 ? "idle" : tasks[prev].name;
 std::string to = run < 0 ? "idle" : tasks[run].name;
 if (run >= 0 && tasks[run].is_server && !ap_queue.empty())
 to += " (serving " + aper[ap_queue.front()].name + ")";
 if (prev != -2) log_ev(t, "context switch " + from + " -> " + to);
 else log_ev(t, "start: " + to);
 prev = run;
 }

 // ---- 6. execute one time unit ----
 if (run < 0) { idle_line[t] = '-'; continue; }
 Task &k = tasks[run];
 k.remaining--;
 if (k.is_server) {
 Aperiodic &a = aper[ap_queue.front()];
 if (a.start < 0) a.start = t;
 a.remaining--;
 timeline[run][t] = a.name.back(); // show which aperiodic job ran
 if (a.remaining == 0) {
 a.finish = t + 1;
 log_ev(t + 1, "aperiodic " + a.name + " done (response " +
 std::to_string(a.finish - a.arrival) + ")");
 ap_queue.pop_front();
 }
 if (k.remaining == 0) k.active = false; // budget used up
 } else {
 timeline[run][t] = '#';
 if (k.remaining == 0) {
 k.active = false;
 k.completed++;
 k.worst_response = std::max(k.worst_response, t + 1 - k.release);
 log_ev(t + 1, k.name + " job done (response " + std::to_string(t + 1 - k.release) + ")");
 }
 }
 }
 idle = idle_line;
 return res;
 }

 void print_timeline(int H) const
 {
 std::printf("\n Timeline (# = periodic task runs, digit n = server runs aperiodic job An, - = idle)\n");
 const int width = 60;
 for (int from = 0; from < H; from += width) {
 int to = std::min(H, from + width);
 std::printf(" %-8s", "time");
 for (int x = from; x < to; x++) std::printf("%c", x % 10 == 0 ? '|' : ' ');
 std::printf("\n %-8s", "");
 for (int x = from; x < to; x += 10) std::printf("%-10d", x);
 std::printf("\n");
 for (size_t i = 0; i < tasks.size(); i++)
 std::printf(" %-8s%s\n", tasks[i].name.c_str(), timeline[i].substr(from, to - from).c_str());
 std::printf(" %-8s%s\n\n", "idle", idle.substr(from, to - from).c_str());
 }
 }

 void print_summary(const Result &r) const
 {
 std::printf("\n Summary: deadline misses = %d, context switches = %d",
 r.misses, r.switches);
 if (r.server_runs > 0) std::printf(", server ran %d time(s)", r.server_runs);
 std::printf("\n");
 }

private:
 std::vector<Task> tasks;
 std::vector<Aperiodic> aper;
 std::deque<int> ap_queue; // indices into aper
 Alg alg;
 std::string idle;
 std::vector<std::string> timeline; // timeline[task_index][time] = char

 int pick(int t, Result &res)
 {
 // Build the ready set: active jobs whose release <= t and not finished
 int best = -1;
 for (size_t i = 0; i < tasks.size(); i++) {
 const Task &k = tasks[i];
 if (!k.is_server && !k.active) continue;
 if (k.is_server && k.remaining <= 0) continue; // server has no budget

 // Server is only eligible if there are aperiodic jobs waiting
 if (k.is_server && ap_queue.empty()) continue;

 if (best == -1) { best = (int)i; continue; }

 const Task &cur = tasks[best];
 if (alg == Alg::RM) {
 // Shorter period = higher priority
 if (k.T < cur.T) best = (int)i;
 else if (k.T == cur.T && k.name < cur.name) best = (int)i;
 } else { // EDF: closest absolute deadline first
 if (k.deadline < cur.deadline) best = (int)i;
 else if (k.deadline == cur.deadline && k.name < cur.name) best = (int)i;
 }
 }
 return best;
 }

 /* Read a task file: lines "P name C T [D]" or "A name arrival C" or "# comment" */
public:
 static bool read_file(const std::string &path, std::vector<Task> &tasks_out, std::vector<Aperiodic> &aper_out)
 {
 std::ifstream f(path);
 if (!f) return false;
 std::string line;
 int lineno = 0;
 auto bad = [&](const std::string &msg) {
 std::fprintf(stderr, "%s:%d: %s\n", path.c_str(), lineno, msg.c_str());
 };
 while (std::getline(f, line)) {
 lineno++;
 // trim
 size_t s = line.find_first_not_of(" \t\r\n");
 if (s == std::string::npos) continue;
 if (line[s] == '#') continue;
 std::istringstream ss(line.substr(s));
 std::string kind;
 if (!(ss >> kind)) continue;
 if (kind == "P") {
 Task t;
 if (!(ss >> t.name >> t.C >> t.T)) bad("expected: P name C T [D]");
 if (!(ss >> t.D)) t.D = t.T; // D is optional
 if (t.C <= 0 || t.T <= 0 || t.D <= 0 || t.D > t.T) bad("need 0 < C and 0 < D <= T");
 if (t.C > t.D) std::fprintf(stderr, "%s:%d: warning: %s has C > D, it can never meet its deadline\n",
 path.c_str(), lineno, t.name.c_str());
 tasks_out.push_back(t);
 } else if (kind == "A") {
 Aperiodic a;
 if (!(ss >> a.name >> a.arrival >> a.C)) bad("expected: A name arrival C");
 if (a.arrival < 0 || a.C <= 0) bad("need arrival >= 0 and C > 0");
 aper_out.push_back(a);
 } else {
 bad("unknown line type (use P for periodic, A for aperiodic, # for comment)");
 }
 }
 return true;
 }

 static std::vector<Aperiodic> random_aperiodic(int count, int H, unsigned seed)
 {
 // Our own tiny generator (LCG), so the same seed gives the same jobs on every
 // compiler and operating system.
 unsigned state = seed;
 auto rnd = [&](int lo, int hi) {
 state = state * 1103515245u + 12345u;
 return lo + (int)((state >> 16) % (unsigned)(hi - lo + 1));
 };
 std::vector<Aperiodic> v;
 for (int i = 0; i < count; i++) {
 Aperiodic a;
 a.name = "A" + std::to_string(i + 1);
 a.arrival = rnd(0, std::max(0, H - 15));
 a.C = rnd(1, 3);
 v.push_back(a);
 }
 std::sort(v.begin(), v.end(), [](const Aperiodic &x, const Aperiodic &y) { return x.arrival < y.arrival; });
 for (size_t i = 0; i < v.size(); i++) v[i].name = "A" + std::to_string(i + 1); // number in arrival order
 return v;
 }

 static void default_tasks(std::vector<Task> &tasks_out)
 {
 // A well-known schedulable task set: U is below the RM bound.
 tasks_out.push_back({"T1", 1, 4, 4, false});
 tasks_out.push_back({"T2", 2, 8, 8, false});
 tasks_out.push_back({"T3", 3, 20, 20, false});
 }

 static void rm_fails_tasks(std::vector<Task> &tasks_out)
 {
 // Task set where RM misses deadlines but EDF does not.
 tasks_out.push_back({"T1", 2, 5, 5, false});
 tasks_out.push_back({"T2", 2, 10, 10, false});
 tasks_out.push_back({"T3", 3, 20, 20, false});
 }
};

int main(int argc, char *argv[])
{
 std::string file, algs = "both";
 int n_aper = 5;
 unsigned seed = 2026;
 bool server = true;

 for (int i = 1; i < argc; i++) {
 std::string o = argv[i];
 auto next = [&]() -> std::string {
 if (i + 1 >= argc) { std::fprintf(stderr, "missing value for %s\n", o.c_str()); std::exit(1); }
 return argv[++i];
 };
 if (o == "-f") file = next();
 else if (o == "-a") algs = next();
 else if (o == "-j") n_aper = std::atoi(next().c_str());
 else if (o == "-s") seed = (unsigned)std::atoi(next().c_str());
 else if (o == "-n") server = false;
 else if (o == "-q") quiet = true;
 else {
 std::fprintf(stderr, "usage: %s [-f tasks.txt] [-a rm|edf|both] [-j N] [-s SEED] [-n] [-q]\n", argv[0]);
 return 1;
 }
 }
 if (algs != "rm" && algs != "edf" && algs != "both") { std::fprintf(stderr, "-a must be rm, edf or both\n"); return 1; }

 std::vector<Task> tasks;
 std::vector<Aperiodic> aper;
 if (!file.empty()) {
 if (!Simulator::read_file(file, tasks, aper)) { std::fprintf(stderr, "cannot open %s\n", file.c_str()); return 1; }
 } else {
 // Default task set
 Simulator::default_tasks(tasks);
 }

 if (tasks.empty()) { std::fprintf(stderr, "no periodic tasks\n"); return 1; }

 if (server) {
 Task s;
 s.name = "Server";
 s.C = SERVER_BUDGET; s.T = SERVER_PERIOD; s.D = SERVER_PERIOD;
 s.is_server = true;
 tasks.push_back(s);
 }

 // Hyper-period = LCM of all periods: after it, the whole pattern repeats.
 int H = 1;
 for (const Task &t : tasks) H = std::lcm(H, t.T);

 if (server && aper.empty()) aper = Simulator::random_aperiodic(n_aper, H, seed);
 if (!server) aper.clear();
 for (Aperiodic &a : aper) a.remaining = a.C;

 analyse(tasks);
 std::printf("\nHyper-period H = LCM of periods = %d\n", H);
 if (!aper.empty()) {
 std::printf("Aperiodic jobs:");
 for (const Aperiodic &a : aper) std::printf(" %s(arrival %d, C=%d)", a.name.c_str(), a.arrival, a.C);
 std::printf("\n");
 }

 for (Alg alg : {Alg::RM, Alg::EDF}) {
 if (algs == "rm" && alg != Alg::RM) continue;
 if (algs == "edf" && alg != Alg::EDF) continue;
 std::printf("\n==================== %s simulation, t = 0 .. %d ====================\n",
 alg == Alg::RM ? "RATE MONOTONIC (RM)" : "EARLIEST DEADLINE FIRST (EDF)", H);
 Simulator sim(tasks, aper, alg);
 Result r = sim.run(H);
 sim.print_timeline(H);
 sim.print_summary(r);
 }
 return 0;
}