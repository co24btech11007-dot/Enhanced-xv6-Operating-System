# Enhanced xv6 Operating System 

This project enhances the xv6 kernel by implementing custom system calls, a System Call-Aware Multi-Level Feedback Queue (SC-MLFQ) scheduler, virtual memory management with page replacement and swapping, and a disk-backed swap subsystem integrated with disk scheduling and RAID concepts.

# Features

# Custom System Calls
- Added custom kernel system calls
- Process relationship queries
- Per-process system call accounting
- Kernel-level process statistics

# SC-MLFQ Scheduler
- Replaced the default Round Robin scheduler
- Implemented a 4-level System Call-Aware Multi-Level Feedback Queue
- CPU-bound process demotion
- Interactive process prioritization
- Global priority boosting to prevent starvation

# Virtual Memory Management
- Lazy page allocation
- Page fault handling
- Global frame table
- Clock page replacement algorithm
- Scheduler-aware page eviction
- Per-process memory statistics

# Swap Management
- Page swapping between physical memory and swap space
- Swap-in and swap-out mechanisms
- Disk-backed swap implementation
- Page restoration on access

# Storage System Enhancements
- Disk scheduling policies
  - FCFS
  - SSTF
- RAID-based storage techniques
  - Striping
  - Mirroring
  - Parity

# Tech Stack
- C
- xv6 (RISC-V)
- QEMU
- GNU Make
- Linux

# Key Concepts Demonstrated
- System Calls
- Process Management
- CPU Scheduling
- Virtual Memory
- Page Replacement
- Page Fault Handling
- Swapping
- Disk Scheduling
- RAID
- Synchronization

# Learning Outcomes

This project provided hands-on experience with core operating system internals by extending the xv6 kernel across multiple subsystems, including process management, scheduling, memory management, and storage. It involved modifying kernel data structures, implementing scheduling and paging algorithms, handling traps and page faults, and integrating multiple OS components into a cohesive system.

# Acknowledgements
- Abhijit Das: Prof at IIT Hyderabad
- CS3523: Operating Systems II