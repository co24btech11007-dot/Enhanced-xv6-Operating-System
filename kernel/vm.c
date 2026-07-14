#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "buf.h"

#define PTE_SWAP (1L << 8) 

#define MAX_SWAP_BLOCKS 1024
#define BITS_PER_BYTE 8

struct {
  struct spinlock lock;
  uchar bitmap[MAX_SWAP_BLOCKS / BITS_PER_BYTE];
} swp_alloc;

int
get_free_swap_block(void)
{
  acquire(&swp_alloc.lock);
  for (int i = 0; i < MAX_SWAP_BLOCKS; i++) {
    int byte = i / BITS_PER_BYTE;
    int bit = i % BITS_PER_BYTE;
    if (!(swp_alloc.bitmap[byte] & (1 << bit))) {
      swp_alloc.bitmap[byte] |= (1 << bit); 
      release(&swp_alloc.lock);
      return i;
    }
  }
  release(&swp_alloc.lock);
  return -1; 
}

void
put_swap_block(int blockno)
{
  if(blockno < 0 || blockno >= MAX_SWAP_BLOCKS)
    panic("put_swap_block: invalid blockno");

  acquire(&swp_alloc.lock);
  int byte = blockno / BITS_PER_BYTE;
  int bit = blockno % BITS_PER_BYTE;
    
  swp_alloc.bitmap[byte] &= ~(1 << bit); 
  release(&swp_alloc.lock);
}

struct frame {
  int used;           
  struct proc *p;     
  uint64 va;          
  int ref_bit;        
  char *pa;           
};

#define MAX_FRAMES 32
struct frame frame_table[MAX_FRAMES];
int clock_hand = 0; 

int get_used_frames(void) {
  int count = 0;
  for(int i = 0; i < MAX_FRAMES; i++) {
    if(frame_table[i].used) count++;
  }
  return count;
}

pagetable_t kernel_pagetable;

extern char etext[];  
extern char trampoline[]; 
extern struct proc proc[NPROC];

pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t) kalloc();
  memset(kpgtbl, 0, PGSIZE);

  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  proc_mapstacks(kpgtbl);
  
  return kpgtbl;
}

void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

void
swapinit(void)
{
  initlock(&swp_alloc.lock, "swp_alloc");
  memset(swp_alloc.bitmap, 0, sizeof(swp_alloc.bitmap));
}

void
kvminithart()
{
  sfence_vma();
  w_satp(MAKE_SATP(kernel_pagetable));
  sfence_vma();
}

pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;

  if(va >= MAXVA)
    return 0;

  pte = walk(pagetable, va, 0);
  if(pte == 0)
    return 0;
  if((*pte & PTE_V) == 0)
    return 0;
  if((*pte & PTE_U) == 0)
    return 0;
  pa = PTE2PA(*pte);
  return pa;
}

int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("mappages: va not aligned");

  if((size % PGSIZE) != 0)
    panic("mappages: size not aligned");

  if(size == 0)
    panic("mappages: size");
  
  a = va;
  last = va + size - PGSIZE;
  for(;;){
    if((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if(*pte & PTE_V)
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t) kalloc();
  if(pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for(a = va; a < va + npages*PGSIZE; a += PGSIZE){
    if((pte = walk(pagetable, a, 0)) == 0) 
      continue;   
      
    if((*pte & PTE_V) == 0) {
      if(*pte & PTE_SWAP) {
        put_swap_block((*pte) >> 10);
        *pte = 0;
      }
      continue;
    }
    
    if(do_free){
      uint64 pa = PTE2PA(*pte);
      kfree((void*)pa);

      if((*pte & PTE_V) && (*pte & PTE_U)){
        // If the page was physically present
        struct proc *p = myproc();
        if(p && p->pagetable == pagetable){
          if(p->resident_pages > 0) p->resident_pages--;
        }
      }
    }
    *pte = 0;
  }
}

uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm)
{
  char *mem;
  uint64 a;

  if(newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for(a = oldsz; a < newsz; a += PGSIZE){
    mem = kalloc();
    if(mem == 0){
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if(mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_R|PTE_U|xperm) != 0){
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
  }
  return newsz;
}

uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if(newsz >= oldsz)
    return oldsz;

  if(PGROUNDUP(newsz) < PGROUNDUP(oldsz)){
    int npages = (PGROUNDUP(oldsz) - PGROUNDUP(newsz)) / PGSIZE;
    uvmunmap(pagetable, PGROUNDUP(newsz), npages, 1);
  }

  return newsz;
}

void
freewalk(pagetable_t pagetable)
{
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R|PTE_W|PTE_X)) == 0){
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if(pte & PTE_V){
      panic("freewalk: leaf");
    }
  }
  kfree((void*)pagetable);
}

void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if(sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz)/PGSIZE, 1);
  freewalk(pagetable);
}

int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  char *mem;

  struct proc *cp = 0;
  for(struct proc *p = proc; p < &proc[NPROC]; p++){
    if(p->pagetable == new) { cp = p; break; }
  }

  for(i = 0; i < sz; i += PGSIZE){
    if((pte = walk(old, i, 0)) == 0)
      continue;   
      
    if((*pte & PTE_V) == 0) {
      if(*pte & PTE_SWAP) {
        int sid = (*pte) >> 10;
        if((mem = kalloc()) == 0) goto err;
        
        swap_in((uint64)sid, mem);
        // put_swap_block(sid); 
        
        flags = PTE_FLAGS(*pte) & ~PTE_SWAP;
        if(mappages(new, i, PGSIZE, (uint64)mem, flags | PTE_V) != 0){
          kfree(mem);
          goto err;
        }
        
        if(cp) {
          register_frame(cp, i, mem);
          cp->resident_pages++;
        }
      }
      continue;
    }
    
    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte);
    if((mem = kalloc()) == 0)
      goto err;
    memmove(mem, (char*)pa, PGSIZE);
    if(mappages(new, i, PGSIZE, (uint64)mem, flags) != 0){
      kfree(mem);
      goto err;
    }
    
    if(cp) {
      register_frame(cp, i, mem);
      cp->resident_pages++;
    }
  }
  return 0;

 err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  
  pte = walk(pagetable, va, 0);
  if(pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

int
copyout(pagetable_t pagetable, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;
  pte_t *pte;

  while(len > 0){
    va0 = PGROUNDDOWN(dstva);
    if(va0 >= MAXVA)
      return -1;
  
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 0)) == 0) {
        return -1;
      }
    }

    pte = walk(pagetable, va0, 0);
    if((*pte & PTE_W) == 0)
      return -1;
      
    n = PGSIZE - (dstva - va0);
    if(n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}

int
copyin(pagetable_t pagetable, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;

  while(len > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 0)) == 0) {
        return -1;
      }
    }
    n = PGSIZE - (srcva - va0);
    if(n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}

int
copyinstr(pagetable_t pagetable, char *dst, uint64 srcva, uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while(got_null == 0 && max > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0)
      return -1;
    n = PGSIZE - (srcva - va0);
    if(n > max)
      n = max;

    char *p = (char *) (pa0 + (srcva - va0));
    while(n > 0){
      if(*p == '\0'){
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }

    srcva = va0 + PGSIZE;
  }
  if(got_null){
    return 0;
  } else {
    return -1;
  }
}

uint64
vmfault(pagetable_t pagetable, uint64 va, int read)
{
  struct proc *p = myproc();
  if (va >= p->sz) return 0;
  va = PGROUNDDOWN(va);

  if(handle_page_fault(va) != 0) {
    return 0;
  }

  return walkaddr(pagetable, va);
}

int
ismapped(pagetable_t pagetable, uint64 va)
{
  pte_t *pte = walk(pagetable, va, 0);
  if (pte == 0){
    return 0;
  }
  if (*pte & PTE_V){
    return 1;
  }
  return 0;
}

int
handle_page_fault(uint64 va)
{
  struct proc *p = myproc();
  va = PGROUNDDOWN(va); 

  pte_t *pte = walk(p->pagetable, va, 0);

  if(pte && (*pte & PTE_SWAP)) {
    if(p->resident_pages >= 32) {
      evict_clock(p); // Pass p to say "evict only from this process"
    }
    int sid = (*pte) >> 10; 
    
    char *mem = kalloc();
    if(mem == 0) return -1;

    swap_in((uint64)sid, mem);
    put_swap_block(sid); // Free slot to prevent leaks

    *pte = PA2PTE(mem) | PTE_W | PTE_R | PTE_U | PTE_V | PTE_X;
    *pte &= ~PTE_SWAP;

    register_frame(p, va, mem);
    p->pages_swapped_in++; 
    p->resident_pages++;
    return 0;
  }

  //segmentation fault
  if(pte && (*pte & PTE_V)) {
    return -1; 
  }

  //fresh page (lazy allocation)
  char *mem = kalloc();
  if(mem == 0) return -1;
  memset(mem, 0, PGSIZE);

  if(mappages(p->pagetable, va, PGSIZE, (uint64)mem, PTE_W|PTE_R|PTE_U|PTE_X) != 0){
    kfree(mem);
    return -1;
  }
  
  register_frame(p, va, mem);
  p->page_faults++;
  p->resident_pages++;
  return 0;
}

// void
void
evict_clock(struct proc *p)
{
  for(int attempts = 0; attempts < MAX_FRAMES * 2; attempts++) { 
    struct frame *f = &frame_table[clock_hand];
    clock_hand = (clock_hand + 1) % MAX_FRAMES;

    if(!f->used || f->p == 0) continue;

    if(p != 0 && f->p != p) continue;
    if(f->ref_bit == 1 || (f->p->level == 0 && attempts < MAX_FRAMES)) {
      f->ref_bit = 0;
      continue; 
    }

    pte_t *pte = walk(f->p->pagetable, f->va, 0);
    if(pte && (*pte & PTE_V)) {
      
      // 1. Save the critical identifiers BEFORE we sleep on the disk!
      // struct proc *owner = f->p;
      uint64 pa = (uint64)f->pa; 
      
      int sid = swap_out(pa); 

      if(sid<0) return;
      
        // 2. We just woke up! Check if the owner process exited and freed this frame 
        // while we were asleep.
      if(f->used && (p == 0 || f->p == p) && (uint64)f->pa == pa) {
        *pte = ((uint64)sid << 10) | PTE_SWAP; 
        *pte &= ~PTE_V; 

        f->p->pages_evicted++;
        f->p->pages_swapped_out++;
        if(f->p->resident_pages > 0) f->p->resident_pages--;

        f->used = 0; 
        f->p=0; //clear the owner
        sfence_vma();
          
        kfree((void*)pa);
        return ; 
      } else {
        put_swap_block(sid);
        return ; 
      }
    }
  }
  return ;
}

void 
register_frame(struct proc *p, uint64 va, char *pa) {
  // 1. Calculate the index
  uint64 addr = (uint64)pa;
  int fid = (addr - KERNBASE) / PGSIZE; 

  // 2. SAFETY CHECK: Only track frames within our table's range
  // If kalloc gives us a page outside MAX_FRAMES, we just don't track it.
  if(fid < 0 || fid >= MAX_FRAMES) {
    return; // Don't panic! Just don't track this specific frame.
  }

  // 3. Only register if there is a valid process owner
  if(p == 0) return;

  frame_table[fid].p = p;
  frame_table[fid].va = va;
  frame_table[fid].pa = pa;
  frame_table[fid].used = 1;
  frame_table[fid].ref_bit = 1;
}

void 
clear_frame(char *pa) {
  uint64 addr = (uint64)pa;
  int fid = (addr - KERNBASE) / PGSIZE;
  
  // Only clear if it's within the range we actually track
  if(fid >= 0 && fid < MAX_FRAMES) {
    frame_table[fid].used = 0;
    frame_table[fid].p = 0;
    frame_table[fid].va = 0;
  }
}
// FIXED: Write 4 blocks per page to prevent buffer overflow
int
swap_out(uint64 pa)
{
  int sid = get_free_swap_block();
  if(sid < 0) return -1;

  uint64 base_b = 5000 + (sid * 4); 
  for(int i = 0; i < 4; i++) {
    struct buf *b = bget(1, base_b + i);
    memmove(b->data, (void*)(pa + i * BSIZE), BSIZE);
    // virtio_disk_rw(b, 1); 
    bwrite(b);
    brelse(b);
  }
  return sid; 
}

// FIXED: Read 4 blocks per page to prevent buffer overflow
void
swap_in(uint64 sid, char *pa)
{
  uint64 base_b = 5000 + (sid * 4);
  for(int i = 0; i < 4; i++){
    struct buf *b = bread(1, base_b + i);
    // virtio_disk_rw(b, 0);
    memmove(pa + i * BSIZE, b->data, BSIZE);
    brelse(b);
  }
}

void frame_init(void) {
  for(int i = 0; i < MAX_FRAMES; i++) frame_table[i].used = 0;
}