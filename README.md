
# MiniOS-Sim

MiniOS-Sim is a command-line operating systems simulator developed in C11 for the CEN 302 Operating Systems course.

## Project Modules

- Module A: CPU Scheduling
- Module B: Process Synchronization
- Module C: Deadlock Management
- Module D: Memory Management
- Capstone: Integrated Kernel or File System Simulator

## Development Environment

- Ubuntu 24.04 LTS (WSL2)
- GCC 13.3
- GNU Make 4.3
- C11
- POSIX Threads

## Build and Run

```bash
make
./minios sched [-a fcfs|sjf|srtf|priority|rr] [-q quantum] <input-file>
```

The scheduling policy defaults to `fcfs`. The `-q` option (default `4`) is only accepted with `-a rr`.
Running `./minios` without arguments prints the usage line and exits with status 1.

Example:

```bash
./minios sched -a fcfs tests/sched-io.txt
```

To remove compiled files:

```bash
make clean
```

## Input Format

Each non-empty line describes one process. Lines starting with `#` are comments.

```text
# pid arrival priority bursts
P1 0 3 2 2 1
P2 1 1 1
```

Bursts alternate between CPU and I/O and must start and end with a CPU burst (odd count).
For example, `P1 0 3 2 2 1` arrives at time 0 with priority 3 and runs CPU 2, I/O 2, CPU 1.

## Testing

### FCFS test (`tests/sched-io.txt`)

The fixture `tests/sched-io.txt` contains two processes, one of which performs I/O.
Its expected FCFS output is stored in `tests/expected/sched-io-fcfs.txt`, computed by hand:

| Time | CPU  | Reason                                                     |
|------|------|------------------------------------------------------------|
| 0-2  | P1   | P1 arrives at 0 and runs its first CPU burst (2 ticks)     |
| 2-3  | P2   | P1 starts I/O (ticks 2-3); P2, ready since 1, runs 1 tick  |
| 3-4  | IDLE | No ready process while P1 is still in I/O                  |
| 4-5  | P1   | P1 returns from I/O at 4 and runs its final CPU burst      |

- P1: waiting 0, response 0, turnaround 5, completion 5
- P2: waiting 1, response 1, turnaround 2, completion 3
- CPU utilization: 4 busy ticks / 5 ticks = 80.00%
- Throughput: 2 processes / 5 ticks = 40.00 processes/100 ticks

To rebuild and verify from a clean state:

```bash
make clean
make
./minios sched -a fcfs tests/sched-io.txt | diff -u tests/expected/sched-io-fcfs.txt -
```

The test passes when `diff` prints nothing and exits with status 0 (check with `echo $?`).
Any difference is shown as a unified diff (`-` expected, `+` actual).

## Project Status

Milestone 1: CPU Scheduling — In progress.

## Author

Efe Adak
