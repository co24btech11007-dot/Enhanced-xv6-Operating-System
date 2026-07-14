#ifndef _KERNEL_TYPES_H_
#define _KERNEL_TYPES_H_

typedef unsigned int   uint;
typedef unsigned short ushort;
typedef unsigned char  uchar;

typedef unsigned char  uint8;
typedef unsigned short uint16;
typedef unsigned int   uint32;
typedef unsigned long  uint64;

typedef uint64 pde_t;

// PA2: shared with user space
struct mlfqinfo {
  int level;
  int ticks[4];
  int times_scheduled;
  int total_syscalls;
};

//for PA3
struct vmstats {
  uint64 page_faults;
  uint64 pages_evicted;
  uint64 pages_swapped_in;
  uint64 pages_swapped_out;
  uint64 resident_pages;
  // PA4 Additions:
  uint64 disk_reads;
  uint64 disk_writes;
  uint64 avg_disk_latency;
  int total_disk_latency;  
  int total_disk_requests;
};

#endif // _KERNEL_TYPES_H_