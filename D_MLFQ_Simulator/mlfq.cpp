/*
 * ============================================================================
 * Problem D: Aging-Enabled Multilevel Feedback Queue (MLFQ) Simulator
 * CSE315 / CSC413 Design of Operating Systems, Programming Assignment Autumn 2026
 * Adapted for Kali Linux (VMware) by student
 * ============================================================================
 *
 * WHAT THIS PROGRAM DOES
 * ----------------------
 * It simulates a CPU scheduler with three ready queues. Time moves in clock
 * ticks of 1 ms. Every tick, the scheduler decides which process uses the CPU.
 *
 * Q1 high priority Round Robin, quantum 4 ms all new processes start here
 * Q2 medium priority Round Robin, quantum 8 ms used up its Q1 quantum
 * Q3 low priority SRTF (shortest remaining used up its Q2 quantum
 * time first) (CPU-bound processes)
 *
 * RULES (the policy implemented, in the order the code applies them)
 * ------------------------------------------------------------------
 * 1. Priority between queues: the CPU always goes to Q1 first, then Q2, then
 * Q3. A lower queue runs only when all higher queues are empty.
 * 2. Preemption: if a process appears in a HIGHER queue than the running one
 * (a new arrival in Q1, or an aged process promoted upwards), the running
 * process is stopped at the end of the current tick. In Q3 (SRTF), a Q3
 * process with a strictly shorter remaining time also preempts.
 * A preempted Q1/Q2 process goes back to the FRONT of its own queue and
 * keeps the part of its quantum it has already used, so it continues the
 * same time slice later (it is not punished for being interrupted).
 * 3. Demotion (feedback): a process that uses its WHOLE quantum without
 * finishing moves down one level: Q1 -> Q2 (tail), Q2 -> Q3.
 * Processes in Q3 have no quantum (SRTF runs until done or preempted).
 * 4. Aging (starvation prevention): every tick, each READY process in Q2 or
 * Q3 adds 1 ms to its "waited without CPU" counter. When the counter
 * becomes greater than 25 ms, the process is promoted ONE level up
 * (Q3 -> Q2 or Q2 -> Q1), goes to the tail of that queue with a fresh
 * quantum, and its counter restarts at 0. The counter also restarts at 0
 * whenever the process gets the CPU.
 *
 * Order of work inside one tick t (from time t to t+1):
 * a) processes with arrival time t enter Q1
 * b) check preemption of the running process (rule 2)
 * c) if the CPU is free, pick the next process (rule 1)
 * d) run it for 1 ms
 * e) aging for every process that waited during this tick (rule 4)
 * f) at time t+1: finished? -> record completion. Quantum used up? -> demote (rule 3)
 *
 * OUTPUT
 * ------
 * - optional event log (-v): arrivals, dispatches, preemptions, demotions, promotions
 * - Gantt chart: which process ran when, and from which queue
 * - table: Arrival, Burst, Completion, Turnaround, Waiting, Response per process
 * Turnaround = Completion - Arrival
 * Waiting = Turnaround - Burst (time spent in ready queues)
 * Response = First run - Arrival (time until it first got the CPU)
 *
 * BUILD / RUN
 * -----------
 * make
 * ./mlfq built-in example workload
 * ./mlfq -v the same, with the full event log
 * ./mlfq -f workload.txt read processes from a file
 * ./mlfq -i type the processes in
 *
 * Workload file format: one process per line "name arrival burst";
 * lines starting with # are comments. Example: P1 0 30
 * ============================================================================
 */

#include <algorithm>
#include <deque>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <fstream>

/* ---- scheduler parameters (from the assignment) ---- */
constexpr int QUANTUM_Q1 = 4; // ms
constexpr int QUANTUM_Q2 = 8; // ms
constexpr int AGING_LIMIT = 25; // promote when waited time > 25 ms

/* The Process Control Block (PCB) of the simulation. */
struct Process {
 std::string name;
 int arrival = 0;
 int burst = 0; // total CPU time needed
 int remaining = 0; // CPU time still needed
 int level = 1; // current queue: 1, 2 or 3
 int slice = 0; // ms used of the current quantum (Q1/Q2 only)
 int waited = 0; // ms waited in Q2/Q3 since it last had the CPU (for aging)
 int first_run = -1; // time it first got the CPU (-1 = not yet)
 int completion = -1; // time it finished
 int demotions = 0, promotions = 0;
};

/* One block of the Gantt chart: process `pid` ran from `start` to `end` in queue `level`. */
struct Segment { int pid; int level; int start; int end; }; // pid -1 = CPU idle

static bool verbose = false;

static void log_event(int t, const std::string &msg)
{
 if (verbose) std::printf(" t=%3d %s\n", t, msg.c_str());
}

static int quantum_of(int level) { return level == 1 ? QUANTUM_Q1 : QUANTUM_Q2; }

/* ===========================================================================
 * The simulator
 * =========================================================================== */
class MLFQ {
public:
 explicit MLFQ(std::vector<Process> procs) : p(std::move(procs)) {}

 void run()
 {
 const int n = (int)p.size();
 int finished = 0;
 int running = -1; // index of the process on the CPU, -1 = none
 int t = 0;

 while (finished < n) {
 // ---- (a) arrivals: new processes always enter Q1 ----
 for (int i = 0; i < n; i++) {
 if (p[i].arrival == t) {
 q[1].push_back(i);
 log_event(t, p[i].name + " arrives -> Q1");
 }
 }

 // ---- (b) preemption check ----
 if (running != -1 && should_preempt(running)) {
 Process &r = p[running];
 log_event(t, r.name + " preempted (Q" + std::to_string(r.level) + ")");
 if (r.level == 3) q[3].push_back(running); // Q3 is not FIFO anyway
 else q[r.level].push_front(running); // keep its place and its slice
 running = -1;
 }

 // ---- (c) dispatch if the CPU is free ----
 if (running == -1) {
 running = pick_next();
 if (running != -1) {
 Process &r = p[running];
 r.waited = 0; // it gets CPU now
 if (r.first_run == -1) r.first_run = t; // for response time
 log_event(t, "dispatch " + r.name + " from Q" + std::to_string(r.level) +
 " (remaining " + std::to_string(r.remaining) + ")");
 }
 }

 // ---- (d) execute one tick ----
 add_to_gantt(running, running == -1 ? 0 : p[running].level, t);
 if (running != -1) {
 p[running].remaining--;
 if (p[running].level != 3) p[running].slice++;
 }

 // ---- (e) aging: everyone who WAITED in Q2/Q3 during this tick ----
 age_ready_queues(t + 1);

 // ---- (f) end of tick, time is now t+1 ----
 t++;
 if (running != -1) {
 Process &r = p[running];
 if (r.remaining == 0) {
 r.completion = t;
 finished++;
 log_event(t, r.name + " finished");
 running = -1;
 } else if (r.level != 3 && r.slice == quantum_of(r.level)) {
 // used its whole quantum: demote one level (feedback)
 r.level++;
 r.slice = 0;
 r.waited = 0;
 r.demotions++;
 q[r.level].push_back(running);
 log_event(t, r.name + " used full quantum -> demoted to Q" + std::to_string(r.level));
 running = -1;
 }
 }
 }
 }

 void print_gantt() const
 {
 std::printf("\nGantt chart (Pn:Qk = process n running from queue k, -- = CPU idle)\n\n");
 // Two text lines: the bars, and under them the time at each '|'.
 // Long charts are wrapped at about 100 characters.
 std::string bars = "|", times = "0";
 for (const Segment &s : gantt) {
 std::string label = s.pid == -1 ? "--" : p[s.pid].name + ":Q" + std::to_string(s.level);
 int pad = std::max(2, 4 - (int)label.size()); // at least one space each side
 std::string cell = std::string(pad / 2, ' ') + label + std::string(pad - pad / 2, ' ');
 if (bars.size() + cell.size() + 1 > 100) { // wrap to a new line
 std::printf(" %s\n %s\n\n", bars.c_str(), times.c_str());
 bars = "|";
 times = std::to_string(s.start);
 }
 bars += cell + "|";
 std::string stamp = std::to_string(s.end);
 while (times.size() + stamp.size() < bars.size()) times += ' '; // align under '|'
 times += stamp;
 }
 std::printf(" %s\n %s\n", bars.c_str(), times.c_str());
 }

 void print_table() const
 {
 std::printf("%-6s %8s %6s %11s %11s %8s %9s %6s %6s\n",
 "Proc", "Arrival", "Burst", "Completion", "Turnaround", "Waiting", "Response",
 "Dem.", "Prom.");
 double sum_tat = 0, sum_wt = 0, sum_rt = 0;
 for (const Process &x : p) {
 int tat = x.completion - x.arrival;
 int wt = tat - x.burst;
 int rt = x.first_run - x.arrival;
 sum_tat += tat; sum_wt += wt; sum_rt += rt;
 std::printf("%-6s %8d %6d %11d %11d %8d %9d %6d %6d\n",
 x.name.c_str(), x.arrival, x.burst, x.completion, tat, wt, rt,
 x.demotions, x.promotions);
 }
 int n = (int)p.size();
 std::printf("%-6s %8s %6s %11s %11.2f %8.2f %9.2f\n", "Avg", "", "", "",
 sum_tat / n, sum_wt / n, sum_rt / n);

 int busy = 0, end = gantt.empty() ? 0 : gantt.back().end;
 for (const Segment &s : gantt) if (s.pid != -1) busy += s.end - s.start;
 int switches = 0;
 for (size_t k = 1; k < gantt.size(); k++) if (gantt[k].pid != gantt[k - 1].pid) switches++;
 std::printf("\nTotal time %d ms, CPU busy %d ms (utilization %.1f%%), context switches %d\n",
 end, busy, end ? 100.0 * busy / end : 0.0, switches);
 }

private:
 std::vector<Process> p;
 std::deque<int> q[4]; // q[1], q[2], q[3] hold indexes into p (q[0] unused)
 std::vector<Segment> gantt;

 /* Highest non-empty queue level, or 4 if all are empty. */
 int top_ready_level() const
 {
 for (int lv = 1; lv <= 3; lv++) if (!q[lv].empty()) return lv;
 return 4;
 }

 /* Q3 is SRTF: index (inside q[3]) of the process with the least remaining time.
 * Ties go to the earlier arrival, then to the order in the input. */
 int shortest_in_q3() const
 {
 int best = -1;
 for (int k = 0; k < (int)q[3].size(); k++) {
 const Process &c = p[q[3][k]];
 if (best == -1) { best = k; continue; }
 const Process &b = p[q[3][best]];
 if (c.remaining < b.remaining ||
 (c.remaining == b.remaining && c.arrival < b.arrival)) best = k;
 }
 return best;
 }

 bool should_preempt(int running) const
 {
 const Process &r = p[running];
 if (top_ready_level() < r.level) return true; // higher queue has work
 if (r.level == 3 && !q[3].empty()) { // SRTF inside Q3
 const Process &s = p[q[3][shortest_in_q3()]];
 if (s.remaining < r.remaining) return true;
 }
 return false;
 }

 int pick_next()
 {
 int lv = top_ready_level();
 if (lv == 4) return -1; // nothing ready: idle
 if (lv == 3) {
 int k = shortest_in_q3();
 int idx = q[3][k];
 q[3].erase(q[3].begin() + k);
 return idx;
 }
 int idx = q[lv].front(); // Round Robin: FIFO
 q[lv].pop_front();
 return idx;
 }

 /* Rule 4. Processes in Q1 do not age (they are already at the top). */
 void age_ready_queues(int now)
 {
 for (int lv = 2; lv <= 3; lv++) {
 for (size_t k = 0; k < q[lv].size();) {
 int idx = q[lv][k];
 Process &x = p[idx];
 x.waited++;
 if (x.waited > AGING_LIMIT) {
 q[lv].erase(q[lv].begin() + (long)k);
 x.level = lv - 1;
 x.slice = 0;
 x.waited = 0;
 x.promotions++;
 q[x.level].push_back(idx);
 log_event(now, x.name + " waited > " + std::to_string(AGING_LIMIT) +
 " ms in Q" + std::to_string(lv) + " -> promoted to Q" +
 std::to_string(x.level));
 } else {
 k++;
 }
 }
 }
 }

 /* Extend the last Gantt block or start a new one. */
 void add_to_gantt(int pid, int level, int t)
 {
 if (!gantt.empty() && gantt.back().pid == pid && gantt.back().level == level &&
 gantt.back().end == t)
 gantt.back().end = t + 1;
 else
 gantt.push_back({pid, level, t, t + 1});
 }
};

/* ===========================================================================
 * Input
 * =========================================================================== */
static std::vector<Process> default_workload()
{
// Chosen so that every rule is visible:
// P1, P2, P5 are long CPU-bound jobs: Q1 -> Q2 -> Q3 (demotion)
// P3 is short and finishes inside its first Q1 quantum
// P6..P14 arrive every 3 ms from t=30 and keep Q1 busy, so the jobs in
// Q2/Q3 starve until aging promotes them (Q2 -> Q1 and Q3 -> Q2)
// P6 arriving at t=30 preempts P2, which is running in Q2
// at t=97 Q3 holds P1 (8 ms left) and P2 (1 ms left): SRTF picks P2
// P15 arrives after everything is done, so the CPU is idle for a while
return {
 {"P1", 0, 28}, {"P2", 1, 20}, {"P3", 2, 3}, {"P4", 3, 6}, {"P5", 4, 15},
 {"P6", 30, 4}, {"P7", 33, 4}, {"P8", 36, 4}, {"P9", 39, 4}, {"P10", 42, 4},
 {"P11", 45, 4}, {"P12", 48, 4}, {"P13", 51, 4}, {"P14", 54, 2}, {"P15", 108, 3},
 };
}

static std::vector<Process> read_workload(std::istream &in, bool prompt)
{
 std::vector<Process> v;
 std::string line;
 int lineno = 0;
 if (prompt) std::printf("Enter one process per line: name arrival burst (empty line to finish)\n> ");
 while (std::getline(in, line)) {
 lineno++;
 if (line.empty()) { if (prompt) break; else continue; }
 if (line[0] == '#') continue;
 std::istringstream ss(line);
 Process x;
 if (!(ss >> x.name >> x.arrival >> x.burst) || x.arrival < 0 || x.burst <= 0) {
 // Keep going, but say exactly which line was ignored and why.
 std::fprintf(stderr, "line %d skipped (need: name arrival>=0 burst>0): %s\n",
 lineno, line.c_str());
 } else {
 v.push_back(x);
 }
 if (prompt) std::printf("> ");
 }
 return v;
}

int main(int argc, char *argv[])
{
 std::vector<Process> procs;
 std::string file;
 bool interactive = false;
 for (int a = 1; a < argc; a++) {
 std::string o = argv[a];
 if (o == "-v") verbose = true;
 else if (o == "-f" && a + 1 < argc) file = argv[++a];
 else if (o == "-i") interactive = true;
 else { std::fprintf(stderr, "usage: %s [-v] [-f workload.txt | -i]\n", argv[0]); return 1; }
 }

 if (!file.empty()) {
 std::ifstream f(file);
 if (!f) { std::fprintf(stderr, "cannot open %s\n", file.c_str()); return 1; }
 procs = read_workload(f, false);
 } else if (interactive) {
 procs = read_workload(std::cin, true);
 } else {
 procs = default_workload();
 }
 if (procs.empty()) { std::fprintf(stderr, "no processes\n"); return 1; }
 for (Process &x : procs) x.remaining = x.burst;

 std::printf("MLFQ: Q1 = RR(q=%d), Q2 = RR(q=%d), Q3 = SRTF, aging after > %d ms waiting in Q2/Q3\n",
 QUANTUM_Q1, QUANTUM_Q2, AGING_LIMIT);
 std::printf("Processes:");
 for (const Process &x : procs) std::printf(" %s(arr %d, burst %d)", x.name.c_str(), x.arrival, x.burst);
 std::printf("\n");
 if (verbose) std::printf("\nEvent log:\n");

 MLFQ sim(procs);
 sim.run();
 sim.print_gantt();
 sim.print_table();
 return 0;
}