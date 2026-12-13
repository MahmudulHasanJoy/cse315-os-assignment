# CSE315 / CSC413 Design of Operating Systems — Programming Assignment (Autumn 2026)

This is my solution to the mandatory section (problems A–E) of the CSE315/CSC413
Operating Systems programming assignment, adapted for Kali Linux 2026.3 running
in VMware Workstation.

## Reference

This project follows the same structure and requirements as the reference
assignment at https://github.com/syedmehedihussain/cse315-programming-assignment
(Shahid Mahmudul Hasan, ID 2310690, Section 4).

## Problems

| Folder | Problem | Language / Platform | Build & Run |
|--------|---------|---------------------|-------------|
| `A_Parallel_Prime_Counter/` | A: Parallel Prime Number Counter | C, Linux (fork, pipe) | `make && ./prime_counter` |
| `B_Cursor_Prison/` | B: Screen Edge Cursor Prison | Windows (Win32 API) | **Not buildable on Linux** — see note below |
| `C_Matrix_Convolution/` | C: Multi-Threaded Sobel Edge Detection | C++, Linux (std::thread) | `make && ./sobel` |
| `D_MLFQ_Simulator/` | D: Aging-Enabled MLFQ Simulator | C++, Linux | `make && ./mlfq` |
| `E_RealTime_Scheduler/` | E: Real-Time Scheduler (RM/EDF + Polling Server) | C++, Linux | `make && ./rtsched` |

## Problem B — Windows-only

Problem B uses the Win32 API (`ClipCursor`, `RegisterHotKey`, `GetForegroundWindow`,
etc.) and cannot be compiled or run on Linux. It requires a Windows desktop
environment with MinGW-w64 or Visual Studio Build Tools. On your Kali Linux VM,
you can skip this problem or implement it separately on a Windows machine.

## Build & Test

All Linux problems (A, C, D, E) use `gcc`, `g++`, and `make`. Each folder has
its own `Makefile` with a `test` target:

```bash
cd A_Parallel_Prime_Counter && make test
cd C_Matrix_Convolution   && make test
cd D_MLFQ_Simulator       && make test
cd E_RealTime_Scheduler   && make test
```

## Environment

Tested on Kali Linux 2026.3 (VMware, amd64) with:
- `gcc`, `g++`, `make` (build-essential)
- POSIX threads (`-pthread`)

Install build tools on Kali if not already present:

```bash
sudo apt update
sudo apt install build-essential
```

## Deliverables

Each problem folder contains:
- Source code file(s)
- `Makefile` for building and testing
- Any data files needed (workload files, task files, etc.)

Package everything as a ZIP archive named strictly as:
`<Section Number>_<ID>_CSE315_<Student Name>.zip`

Example: `2_2311960_CSE315_Md_Mahmudul_Hasan.zip`
