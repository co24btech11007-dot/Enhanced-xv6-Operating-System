#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"
#include "virtio.h"
#include "proc.h"

#define N_DISKS 4  

void compute_raid5_parity(uchar *data_blocks[], uchar *parity_out);

#define D_SZ 2000 // Give each simulated disk a zone of 2000 blocks

void
map_raid5(uint64 logical_b, int *disk_id, uint64 *physical_b)
{
  uint64 rel = logical_b - 5000;
  uint64 row = rel / (N_DISKS - 1);
  int parity_disk = row % N_DISKS; 
  int data_offset = rel % (N_DISKS - 1);
  
  if (data_offset >= parity_disk) {
    *disk_id = data_offset + 1;
  } else {
    *disk_id = data_offset;
  }
  
  // Chunked Layout: Pushes the disks thousands of blocks apart
  *physical_b = 5000 + (*disk_id * D_SZ) + row; 
}

#define R(r) ((volatile uint32 *)(VIRTIO0 + (r)))

#define FCFS 0
#define SSTF 1

struct {
  struct spinlock lock;
  int current_policy;      
  uint64 head_pos;         
  uint64 reads;
  uint64 writes;
  uint64 total_latency;
} disk_stats;

#define MAX_DISK_REQUESTS 64

struct disk_request {
  struct buf *b;
  uint64 block_no;
  int is_used;
  int priority; 
  int is_write;
};

struct {
  struct spinlock lock;
  struct disk_request reqs[MAX_DISK_REQUESTS];
  int count;
} disk_queue;

static struct disk {
  struct virtq_desc *desc;
  struct virtq_avail *avail;
  struct virtq_used *used;

  char free[NUM];  
  uint16 used_idx; 

  struct {
    struct buf *b;
    char status;
  } info[NUM];

  struct virtio_blk_req ops[NUM];
  
  struct spinlock vdisk_lock;

  struct buf *inflight;
  
} disk;

void
virtio_disk_init(void)
{
  initlock(&disk_stats.lock, "disk_stats");
  disk_stats.current_policy = FCFS; 
  disk_stats.head_pos = 0;          
  disk_stats.reads = 0;             
  disk_stats.writes = 0;            
  disk_stats.total_latency = 0;     

  initlock(&disk_queue.lock, "disk_queue");
  disk_queue.count = 0;
  for(int i = 0; i < MAX_DISK_REQUESTS; i++){
    disk_queue.reqs[i].is_used = 0;
  }

  uint32 status = 0;

  initlock(&disk.vdisk_lock, "virtio_disk");

  if(*R(VIRTIO_MMIO_MAGIC_VALUE) != 0x74726976 ||
     *R(VIRTIO_MMIO_VERSION) != 2 ||
     *R(VIRTIO_MMIO_DEVICE_ID) != 2 ||
     *R(VIRTIO_MMIO_VENDOR_ID) != 0x554d4551){
    panic("could not find virtio disk");
  }
  
  *R(VIRTIO_MMIO_STATUS) = status;
  status |= VIRTIO_CONFIG_S_ACKNOWLEDGE;
  *R(VIRTIO_MMIO_STATUS) = status;
  status |= VIRTIO_CONFIG_S_DRIVER;
  *R(VIRTIO_MMIO_STATUS) = status;

  uint64 features = *R(VIRTIO_MMIO_DEVICE_FEATURES);
  features &= ~(1 << VIRTIO_BLK_F_RO);
  features &= ~(1 << VIRTIO_BLK_F_SCSI);
  features &= ~(1 << VIRTIO_BLK_F_CONFIG_WCE);
  features &= ~(1 << VIRTIO_BLK_F_MQ);
  features &= ~(1 << VIRTIO_F_ANY_LAYOUT);
  features &= ~(1 << VIRTIO_RING_F_EVENT_IDX);
  features &= ~(1 << VIRTIO_RING_F_INDIRECT_DESC);
  *R(VIRTIO_MMIO_DRIVER_FEATURES) = features;

  status |= VIRTIO_CONFIG_S_FEATURES_OK;
  *R(VIRTIO_MMIO_STATUS) = status;

  status = *R(VIRTIO_MMIO_STATUS);
  if(!(status & VIRTIO_CONFIG_S_FEATURES_OK))
    panic("virtio disk FEATURES_OK unset");

  *R(VIRTIO_MMIO_QUEUE_SEL) = 0;

  if(*R(VIRTIO_MMIO_QUEUE_READY))
    panic("virtio disk should not be ready");

  uint32 max = *R(VIRTIO_MMIO_QUEUE_NUM_MAX);
  if(max == 0)
    panic("virtio disk has no queue 0");
  if(max < NUM)
    panic("virtio disk max queue too short");

  disk.desc = kalloc();
  disk.avail = kalloc();
  disk.used = kalloc();
  if(!disk.desc || !disk.avail || !disk.used)
    panic("virtio disk kalloc");
  memset(disk.desc, 0, PGSIZE);
  memset(disk.avail, 0, PGSIZE);
  memset(disk.used, 0, PGSIZE);

  *R(VIRTIO_MMIO_QUEUE_NUM) = NUM;

  *R(VIRTIO_MMIO_QUEUE_DESC_LOW) = (uint64)disk.desc;
  *R(VIRTIO_MMIO_QUEUE_DESC_HIGH) = (uint64)disk.desc >> 32;
  *R(VIRTIO_MMIO_DRIVER_DESC_LOW) = (uint64)disk.avail;
  *R(VIRTIO_MMIO_DRIVER_DESC_HIGH) = (uint64)disk.avail >> 32;
  *R(VIRTIO_MMIO_DEVICE_DESC_LOW) = (uint64)disk.used;
  *R(VIRTIO_MMIO_DEVICE_DESC_HIGH) = (uint64)disk.used >> 32;

  *R(VIRTIO_MMIO_QUEUE_READY) = 0x1;

  for(int i = 0; i < NUM; i++)
    disk.free[i] = 1;

  status |= VIRTIO_CONFIG_S_DRIVER_OK;
  *R(VIRTIO_MMIO_STATUS) = status;
}

static int
alloc_desc()
{
  for(int i = 0; i < NUM; i++){
    if(disk.free[i]){
      disk.free[i] = 0;
      return i;
    }
  }
  return -1;
}

static void
free_desc(int i)
{
  if(i >= NUM)
    panic("free_desc 1");
  if(disk.free[i])
    panic("free_desc 2");
  disk.desc[i].addr = 0;
  disk.desc[i].len = 0;
  disk.desc[i].flags = 0;
  disk.desc[i].next = 0;
  disk.free[i] = 1;
  wakeup(&disk.free[0]);
}

static void
free_chain(int i)
{
  while(1){
    int flag = disk.desc[i].flags;
    int nxt = disk.desc[i].next;
    free_desc(i);
    if(flag & VRING_DESC_F_NEXT)
      i = nxt;
    else
      break;
  }
}

static int
alloc3_desc(int *idx)
{
  for(int i = 0; i < 3; i++){
    idx[i] = alloc_desc();
    if(idx[i] < 0){
      for(int j = 0; j < i; j++)
        free_desc(idx[j]);
      return -1;
    }
  }
  return 0;
}

static int
get_next_request(void)
{
  int best_idx = -1;
  uint64 min_dist = 0xFFFFFFFFFFFFFFFFULL;
  int highest_prio = 4; // Start lower than lowest possible priority
  
  int policy = disk_stats.current_policy;
  uint64 head = disk_stats.head_pos;

  for(int i = 0; i < MAX_DISK_REQUESTS; i++){
    if(!disk_queue.reqs[i].is_used) continue;

    int req_prio = disk_queue.reqs[i].priority;

    // 1. Respect MLFQ Priority FIRST
    if(req_prio < highest_prio) {
        highest_prio = req_prio;
        best_idx = i;
        if (policy == SSTF) {
            uint64 bno = disk_queue.reqs[i].block_no;
            min_dist = (bno > head) ? (bno - head) : (head - bno);
        }
    } 
    // 2. If priorities match, THEN apply the FCFS/SSTF policy
    else if (req_prio == highest_prio) {
        if(policy == SSTF){
          uint64 bno = disk_queue.reqs[i].block_no;
          uint64 dist = (bno > head) ? (bno - head) : (head - bno);
          if(dist < min_dist){
            min_dist = dist;
            best_idx = i;
          }
        }
    }
  }
  return best_idx;
}

void
vdisk_start(struct buf *b, int write)
{
  acquire(&disk.vdisk_lock);
  // b->lat = calculate_latency(b->blockno);

  int disk_id = -1;     
  uint64 phys_block = 0; 
  uint64 sector;

  if(b->blockno < 5000) {
    sector = b->blockno * (BSIZE / 512);
  } else {
    map_raid5(b->blockno, &disk_id, &phys_block);
    sector = phys_block * (BSIZE / 512);
  }

  b->lat = calculate_latency(phys_block);

  int idx[3];
  while(alloc3_desc(idx) < 0) sleep(&disk.free[0], &disk.vdisk_lock);

  struct virtio_blk_req *req = &disk.ops[idx[0]];
  req->type = write ? VIRTIO_BLK_T_OUT : VIRTIO_BLK_T_IN;
  req->sector = sector;

  disk.desc[idx[0]].addr = (uint64)req;
  disk.desc[idx[0]].len = sizeof(struct virtio_blk_req);
  disk.desc[idx[0]].flags = VRING_DESC_F_NEXT;
  disk.desc[idx[0]].next = idx[1];

  disk.desc[idx[1]].addr = (uint64)b->data;
  disk.desc[idx[1]].len = BSIZE;
  disk.desc[idx[1]].flags = (write ? 0 : VRING_DESC_F_WRITE) | VRING_DESC_F_NEXT;
  disk.desc[idx[1]].next = idx[2];

  disk.info[idx[0]].status = 0xff;
  disk.desc[idx[2]].addr = (uint64)&disk.info[idx[0]].status;
  disk.desc[idx[2]].len = 1;
  disk.desc[idx[2]].flags = VRING_DESC_F_WRITE;

  // CRITICAL: Set this to 0 so the interrupt doesn't prematurely wake the user process!
  disk.info[idx[0]].b = 0; 
  disk.avail->ring[disk.avail->idx % NUM] = idx[0];
  __sync_synchronize();
  disk.avail->idx += 1;
  *R(VIRTIO_MMIO_QUEUE_NOTIFY) = 0;

  while(disk.info[idx[0]].status == 0xff) {
    sleep(&disk.info[idx[0]], &disk.vdisk_lock);
  }

  // RAID 5 Data Reconstruction
  if(!write && disk.info[idx[0]].status != 0 && b->blockno >= 5000) {
    uint64 logical_b = b->blockno;
    uint64 rel = logical_b - 5000;
    uint64 row = rel / (N_DISKS - 1);
    
    static uchar rebuild_buf[BSIZE];
    memset(rebuild_buf, 0, BSIZE);
    
    for(int d = 0; d < N_DISKS; d++){
        if(d == disk_id) continue; // Skip broken disk
        
        uint64 sib_phys = 5000 + (d * N_DISKS) + row;
        int s_idx[3];
        while(alloc3_desc(s_idx) < 0) sleep(&disk.free[0], &disk.vdisk_lock);
        
        struct virtio_blk_req *s_req = &disk.ops[s_idx[0]];
        s_req->type = VIRTIO_BLK_T_IN;
        s_req->sector = sib_phys * (BSIZE / 512);

        disk.desc[s_idx[0]].addr = (uint64)s_req;
        disk.desc[s_idx[0]].len = sizeof(struct virtio_blk_req);
        disk.desc[s_idx[0]].flags = VRING_DESC_F_NEXT;
        disk.desc[s_idx[0]].next = s_idx[1];

        static uchar sib_data[BSIZE];
        disk.desc[s_idx[1]].addr = (uint64)sib_data;
        disk.desc[s_idx[1]].len = BSIZE;
        disk.desc[s_idx[1]].flags = VRING_DESC_F_WRITE | VRING_DESC_F_NEXT;
        disk.desc[s_idx[1]].next = s_idx[2];

        disk.info[s_idx[0]].status = 0xff;
        disk.desc[s_idx[2]].addr = (uint64)&disk.info[s_idx[0]].status;
        disk.desc[s_idx[2]].len = 1;
        disk.desc[s_idx[2]].flags = VRING_DESC_F_WRITE;

        disk.info[s_idx[0]].b = 0; 
        disk.avail->ring[disk.avail->idx % NUM] = s_idx[0];
        __sync_synchronize();
        disk.avail->idx += 1;
        *R(VIRTIO_MMIO_QUEUE_NOTIFY) = 0;

        while(disk.info[s_idx[0]].status == 0xff) {
            sleep(&disk.info[s_idx[0]], &disk.vdisk_lock);
        }
        
        for(int j=0; j<BSIZE; j++) rebuild_buf[j] ^= sib_data[j];
        free_chain(s_idx[0]);
    }
    memmove(b->data, rebuild_buf, BSIZE);
    disk.info[idx[0]].status = 0; 
  }
  free_chain(idx[0]);

  // RAID 5 Parity Write
  if(write && b->blockno >= 5000) { 
    uint64 rel = b->blockno - 5000;
    uint64 row = rel / (N_DISKS - 1);
    int parity_disk = row % N_DISKS;
    
    static uchar parity_buf[BSIZE]; 
    memset(parity_buf, 0, BSIZE);
    
    uchar *data_blocks[3]; 
    int data_idx = 0;
    static uchar temp_sib_data[3][BSIZE]; 
    
    for(int d = 0; d < N_DISKS; d++){
        if(d == parity_disk) continue;
        
        if(d == disk_id) {
             data_blocks[data_idx++] = b->data; 
             continue;
        }

        uint64 sib_phys = 5000 + (d * N_DISKS) + row;
        int s_idx[3];
        while(alloc3_desc(s_idx) < 0) sleep(&disk.free[0], &disk.vdisk_lock);
        
        struct virtio_blk_req *s_req = &disk.ops[s_idx[0]];
        s_req->type = VIRTIO_BLK_T_IN;
        s_req->sector = sib_phys * (BSIZE / 512);

        disk.desc[s_idx[0]].addr = (uint64)s_req;
        disk.desc[s_idx[0]].len = sizeof(struct virtio_blk_req);
        disk.desc[s_idx[0]].flags = VRING_DESC_F_NEXT;
        disk.desc[s_idx[0]].next = s_idx[1];

        disk.desc[s_idx[1]].addr = (uint64)temp_sib_data[data_idx];
        disk.desc[s_idx[1]].len = BSIZE;
        disk.desc[s_idx[1]].flags = VRING_DESC_F_WRITE | VRING_DESC_F_NEXT;
        disk.desc[s_idx[1]].next = s_idx[2];

        disk.info[s_idx[0]].status = 0xff;
        disk.desc[s_idx[2]].addr = (uint64)&disk.info[s_idx[0]].status;
        disk.desc[s_idx[2]].len = 1;
        disk.desc[s_idx[2]].flags = VRING_DESC_F_WRITE;

        disk.info[s_idx[0]].b = 0; 
        disk.avail->ring[disk.avail->idx % NUM] = s_idx[0];
        __sync_synchronize();
        disk.avail->idx += 1;
        *R(VIRTIO_MMIO_QUEUE_NOTIFY) = 0;

        while(disk.info[s_idx[0]].status == 0xff) {
            sleep(&disk.info[s_idx[0]], &disk.vdisk_lock);
        }
        
        // data_blocks[data_idx++] = temp_sib_data[data_idx-1];
        data_blocks[data_idx] = temp_sib_data[data_idx];
        data_idx++;
        free_chain(s_idx[0]);
    }

    compute_raid5_parity(data_blocks, parity_buf);

    while(alloc3_desc(idx) < 0) sleep(&disk.free[0], &disk.vdisk_lock);
    
    struct virtio_blk_req *p_req = &disk.ops[idx[0]];
    p_req->type = VIRTIO_BLK_T_OUT;
    p_req->sector = (5000 + (parity_disk * D_SZ) + row) * (BSIZE / 512);

    disk.desc[idx[0]].addr = (uint64)p_req;
    disk.desc[idx[0]].len = sizeof(struct virtio_blk_req);
    disk.desc[idx[0]].flags = VRING_DESC_F_NEXT;
    disk.desc[idx[0]].next = idx[1];

    disk.desc[idx[1]].addr = (uint64)parity_buf; 
    disk.desc[idx[1]].len = BSIZE;
    disk.desc[idx[1]].flags = VRING_DESC_F_NEXT;
    disk.desc[idx[1]].next = idx[2];

    disk.info[idx[0]].status = 0xff;
    disk.info[idx[0]].b = 0; 
    
    disk.desc[idx[2]].addr = (uint64)&disk.info[idx[0]].status;
    disk.desc[idx[2]].len = 1;
    disk.desc[idx[2]].flags = VRING_DESC_F_WRITE;

    disk.avail->ring[disk.avail->idx % NUM] = idx[0];
    __sync_synchronize();
    disk.avail->idx += 1;
    *R(VIRTIO_MMIO_QUEUE_NOTIFY) = 0;

    while(disk.info[idx[0]].status == 0xff) {
      sleep(&disk.info[idx[0]], &disk.vdisk_lock);
    }
    free_chain(idx[0]);
  }
  release(&disk.vdisk_lock);
}

void
virtio_disk_rw(struct buf *b, int write)
{
  acquire(&disk_stats.lock);
  if(write) disk_stats.writes++; else disk_stats.reads++;
  release(&disk_stats.lock);

  b->disk = 1; // 1 means pending. User thread will sleep until this is 0.

  acquire(&disk_queue.lock);
  int i;
  for(i = 0; i < MAX_DISK_REQUESTS; i++)
    if(!disk_queue.reqs[i].is_used) break;
  if(i == MAX_DISK_REQUESTS) panic("virtio_disk_rw: queue full");

  disk_queue.reqs[i].b = b;
  disk_queue.reqs[i].block_no = b->blockno;
  disk_queue.reqs[i].is_write = write; 
  disk_queue.reqs[i].is_used = 1;
  if(b->proc) disk_queue.reqs[i].priority = b->proc->level;
  else disk_queue.reqs[i].priority = 3;
  disk_queue.count++;
  
  // Worker-Thread Queue Implementation
  while(b->disk == 1) {
      if(disk.inflight == 0) {
          int next_idx = get_next_request();
          if(next_idx != -1) {
              struct buf *next_b = disk_queue.reqs[next_idx].b;
              int n_write = disk_queue.reqs[next_idx].is_write;
              disk_queue.reqs[next_idx].is_used = 0;
              disk_queue.count--;
              disk.inflight = next_b;
              release(&disk_queue.lock);

              // Step 1: Thread drives the disk for the queue
              vdisk_start(next_b, n_write);

              // Step 2: Mark the request as done and wake up the owning thread
              acquire(&disk.vdisk_lock);
              next_b->disk = 0;
              
              if(next_b->proc) {
                 if(n_write) next_b->proc->d_writes++; else next_b->proc->d_reads++;
                 next_b->proc->tot_lat += next_b->lat;
                 uint tot_io = next_b->proc->d_reads + next_b->proc->d_writes;
                 next_b->proc->avg_lat = next_b->proc->tot_lat / tot_io;
              }
              
              wakeup(next_b);
              release(&disk.vdisk_lock);

              // Step 3: Check if there is more work to do
              acquire(&disk_queue.lock);
              disk.inflight = 0;
              wakeup(&disk_queue); // Wake up other waiting threads
          }
      } else {
          // The disk is busy, so we sleep until it is our turn, OR our buffer is finished
          sleep(b, &disk_queue.lock);
      }
  }
  release(&disk_queue.lock);
}

void
virtio_disk_intr()
{
  acquire(&disk.vdisk_lock);
  *R(VIRTIO_MMIO_INTERRUPT_ACK) = *R(VIRTIO_MMIO_INTERRUPT_STATUS) & 0x3;
  __sync_synchronize();

  while(disk.used_idx != disk.used->idx){
    int id = disk.used->ring[disk.used_idx % NUM].id;

    if(disk.info[id].status != 0) {
      // Error is caught and recovered by vdisk_start rebuilding
    }

    struct buf *b = disk.info[id].b;
    if(b) {
      b->disk = 0;
      wakeup(b);
    } else {
      // Wakes up vdisk_start which is securely sleeping
      wakeup(&disk.info[id]);
    }

    disk.used_idx += 1;
  }
  release(&disk.vdisk_lock);
}

int
setdisksched(int policy)
{
  if(policy < 0 || policy > 1) 
    return -1;
  
  acquire(&disk_stats.lock);
  disk_stats.current_policy = policy;

  disk_stats.reads = 0;
  disk_stats.writes = 0;
  disk_stats.total_latency = 0;
  
  release(&disk_stats.lock);
  return 0;
}

#define DISK_C 10 

uint64
calculate_latency(uint64 target_block)
{
  uint64 diff;
  acquire(&disk_stats.lock);
  
  if(target_block > disk_stats.head_pos)
    diff = target_block - disk_stats.head_pos;
  else
    diff = disk_stats.head_pos - target_block;
  
  uint64 latency = diff + DISK_C; 
  
  disk_stats.head_pos = target_block;
  
  disk_stats.total_latency += latency;
  
  release(&disk_stats.lock);
  return latency;
}

void
compute_raid5_parity(uchar *data_blocks[], uchar *parity_out)
{
  for (int i = 0; i < BSIZE; i++) {
    parity_out[i] = data_blocks[0][i] ^ data_blocks[1][i] ^ data_blocks[2][i];
  }
}