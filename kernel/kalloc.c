// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

#define TOTAL_PAGES ((PHYSTOP - KERNBASE) / PGSIZE)  // 32768 pages
#define PA2INDEX(pa) (((uint64)pa - KERNBASE) / PGSIZE)

#define SUPERPAGE_SIZE 0x200000
#define NUM_SUPERPAGES 8



void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
	char ref[TOTAL_PAGES];
} kmem;

struct {
	struct spinlock lock;
	uint64 pages[NUM_SUPERPAGES];
	int used[NUM_SUPERPAGES];
} superpool;

void superpool_init() {
	initlock(&superpool.lock,"superpool");
	
	uint64 pa = PGROUNDUP((uint64)end);
	pa = (pa + SUPERPAGE_SIZE - 1) & ~(SUPERPAGE_SIZE - 1);
	
	acquire(&superpool.lock);
	for (int i = 0;i < NUM_SUPERPAGES;i++) {
		if(pa + SUPERPAGE_SIZE <= PHYSTOP) {
			superpool.pages[i] = pa;
			pa += SUPERPAGE_SIZE;
		}
	}
	release(&superpool.lock);
}

void
kinit()
{
	superpool_init();
	initlock(&kmem.lock, "kmem");
  	freerange(end, (void*)PHYSTOP);
}



// a helper func
int
is_in_superpool(uint64 pa) {
	for (int i = 0;i < NUM_SUPERPAGES;i++) {
		if(pa >= superpool.pages[i] && pa < superpool.pages[i] + SUPERPAGE_SIZE) {
			return 1;
		}
	}
	return 0;
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
   if(!is_in_superpool((uint64)p)) kfree(p);
}



void* superalloc() {
	acquire(&superpool.lock);
	for (int i = 0;i < NUM_SUPERPAGES;i++) {
		if(!superpool.used[i]) {
			superpool.used[i] = 1;
			release(&superpool.lock);
			memset((void*)superpool.pages[i],0,SUPERPAGE_SIZE);
			return (void *)superpool.pages[i];
		}
	}
	release(&superpool.lock);
	return 0;
}

void superfree(void * pa) {
	uint64 addr = (uint64)pa;
	if(addr % SUPERPAGE_SIZE != 0)
		panic("superfree : addr not aligned\n");

	acquire(&superpool.lock);
	for(int i = 0;i < NUM_SUPERPAGES;i++) {
		if (superpool.pages[i] == addr) {
			superpool.used[i] = 0;
			release(&superpool.lock);
			return;
		}
	}
	release(&superpool.lock);
	panic("invalid addr\n");
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

	kmem.ref[PA2INDEX(pa)] = 0;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if(r) {
    kmem.freelist = r->next;
		kmem.ref[PA2INDEX(r)] = 1;
	}

  release(&kmem.lock);

  if(r)
    memset((char*)r, 5, PGSIZE); // fill with junk
  return (void*)r;
}

// improvement, this is for the case of a programes in need of the 2MB hugep
// ages (megapage),return 0 to say the failure to find a contiguous 2MB bloc
// in the RAM

void *
kalloc_superpage(void){
	acquire(&kmem.lock);
	for (uint64 base = KERNBASE; base + 0x200000 <= PHYSTOP;
			base += 0x2000000) {
		if(base < (uint64)end)
			continue;
		int start_idx = PA2INDEX(base);
		int is_free_block = 1;
		for (int i = 0;i < 512;i++){
			if(kmem.ref[start_idx + i] != 0) {
				is_free_block = 0;
				break;
			}
		}
		if(is_free_block) {
			for (int i = 0;i < 512;i++) {
				kmem.ref[start_idx + i] = 1;	
			}

			for (int i = 0;i < 512;i++) {
				uint64 target_pa = base + i * PGSIZE;
				struct run* r = kmem.freelist;
				while(r) {
					if((uint64) r == target_pa) {
						r = r->next;
						break;
					}
					r = r->next;
				}
			}
			release(&kmem.lock);
			memset((void*)base ,0,0x2000000);
		}
	}
	release(&kmem.lock);
	return 0;
}

void
kfree_superpage(void* pa) {
	uint64 base = (uint64) pa;
	if(base % 0x2000000 != 0)
		panic("kfree_superpage: unaligned\n");
	for (int i = 0;i < 512;i++) {
		kfree((void*) (base + i * PGSIZE));
	}
}
