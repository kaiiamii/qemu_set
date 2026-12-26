/* See COPYRIGHT for copyright information. */

#include <inc/x86.h>
#include <inc/mmu.h>
#include <inc/error.h>
#include <inc/string.h>
#include <inc/assert.h>
#include <inc/elf.h>
#include <inc/vsyscall.h>

#include <kern/env.h>
#include <kern/kdebug.h>
#include <kern/macro.h>
#include <kern/monitor.h>
#include <kern/pmap.h>
#include <kern/pmap.h>
#include <kern/sched.h>
#include <kern/timer.h>
#include <kern/traceopt.h>
#include <kern/trap.h>
#include <kern/vsyscall.h>

/* Currently active environment */
struct Env *curenv = NULL;

#ifdef CONFIG_KSPACE
/* All environments */
struct Env env_array[NENV];
struct Env *envs = env_array;
#else
/* All environments */
struct Env *envs = NULL;
#endif

/* Virtual syscall page address */
volatile int *vsys;

/* Free environment list
 * (linked by Env->env_link) */
static struct Env *env_free_list;


/* NOTE: Should be at least LOGNENV */
#define ENVGENSHIFT 12

/* Converts an envid to an env pointer.
 * If checkperm is set, the specified environment must be either the
 * current environment or an immediate child of the current environment.
 *
 * RETURNS
 *     0 on success, -E_BAD_ENV on error.
 *   On success, sets *env_store to the environment.
 *   On error, sets *env_store to NULL. */
int
envid2env(envid_t envid, struct Env **env_store, bool need_check_perm) {
    struct Env *env;

    /* If envid is zero, return the current environment. */
    if (!envid) {
        *env_store = curenv;
        return 0;
    }

    /* Look up the Env structure via the index part of the envid,
     * then check the env_id field in that struct Env
     * to ensure that the envid is not stale
     * (i.e., does not refer to a _previous_ environment
     * that used the same slot in the envs[] array). */
    env = &envs[ENVX(envid)];
    if (env->env_status == ENV_FREE || env->env_id != envid) {
        *env_store = NULL;
        return -E_BAD_ENV;
    }

    /* Check that the calling environment has legitimate permission
     * to manipulate the specified environment.
     * If checkperm is set, the specified environment
     * must be either the current environment
     * or an immediate child of the current environment. */
    if (need_check_perm && env != curenv && env->env_parent_id != curenv->env_id) {
        *env_store = NULL;
        return -E_BAD_ENV;
    }

    *env_store = env;
    return 0;
}

/* Mark all environments in 'envs' as free, set their env_ids to 0,
 * and insert them into the env_free_list.
 * Make sure the environments are in the free list in the same order
 * they are in the envs array (i.e., so that the first call to
 * env_alloc() returns envs[0]).
 */
void
env_init(void) {
    /* Allocate vsys array with kzalloc_region().
     * Don't forget about rounding.
     * kzalloc_region only works with current_space != NULL */
    // LAB 12: Your code here

    /* Allocate envs array with kzalloc_region().
     * kzalloc_region() only works with current_space != NULL. */
    envs = kzalloc_region(NENV * sizeof(*envs));
    memset(envs, 0, ROUNDUP(NENV * sizeof(*envs), PAGE_SIZE));

    /* Map envs to UENVS read-only, but user-accessible. */
    map_region(current_space, UENVS, &kspace, (uintptr_t)envs,
               UENVS_SIZE, PROT_R | PROT_USER_);

    /* Set up envs array (Lab 3). */
    env_free_list = &envs[0];
    for (size_t i = 0; i < NENV - 1; i++) {
        envs[i].env_id = 0;
        envs[i].env_link = &envs[i + 1];
    }
    // envs[NENV - 1].env_id = 0;
    // envs[NENV - 1].env_link = NULL;
    vsys = kzalloc_region(UVSYS_SIZE);
    memset((void *)vsys, 0, ROUNDUP(UVSYS_SIZE, PAGE_SIZE));
    map_region(current_space, UVSYS, &kspace, (uintptr_t)vsys, UVSYS_SIZE, PROT_R | PROT_USER_);

}

/* Allocates and initializes a new environment.
 * On success, the new environment is stored in *newenv_store.
 *
 * Returns
 *     0 on success, < 0 on failure.
 * Errors
 *    -E_NO_FREE_ENV if all NENVS environments are allocated
 *    -E_NO_MEM on memory exhaustion
 */
int
env_alloc(struct Env **newenv_store, envid_t parent_id, enum EnvType type) {

    struct Env *env;
    if (!(env = env_free_list))
        return -E_NO_FREE_ENV;

    /* Allocate and set up the page directory for this environment. */
    int res = init_address_space(&env->address_space);
    if (res < 0) return res;

    /* Generate an env_id for this environment */
    int32_t generation = (env->env_id + (1 << ENVGENSHIFT)) & ~(NENV - 1);
    /* Don't create a negative env_id */
    if (generation <= 0) generation = 1 << ENVGENSHIFT;
    env->env_id = generation | (env - envs);

    /* Set the basic status variables */
    env->env_parent_id = parent_id;
#ifdef CONFIG_KSPACE
    env->env_type = ENV_TYPE_KERNEL;
#else
    env->env_type = type;
#endif
    env->env_status = ENV_RUNNABLE;
    env->env_runs = 0;


    if (parent_id) {
        env->env_uid = envs[ENVX(parent_id)].env_uid;
        env->env_gid = envs[ENVX(parent_id)].env_gid;
    } else {
        env->env_uid = 0;
        env->env_gid = 0;
    }
        /* Initialize or inherit the current working directory. */
    struct Env *parent = NULL;

    memset(env->workpath, 0, sizeof(env->workpath));

    if (parent_id != 0 &&
        envid2env(parent_id, &parent, false) == 0 &&
        parent) {
        memcpy(env->workpath, parent->workpath,
            sizeof(env->workpath));
    } else {
        strcpy(env->workpath, "/");
    }
    /* Clear out all the saved register state,
     * to prevent the register values
     * of a prior environment inhabiting this Env structure
     * from "leaking" into our new environment */
    memset(&env->env_tf, 0, sizeof(env->env_tf));

    /* Set up appropriate initial values for the segment registers.
     * GD_UD is the user data (KD - kernel data) segment selector in the GDT, and
     * GD_UT is the user text (KT - kernel text) segment selector (see inc/memlayout.h).
     * The low 2 bits of each segment register contains the
     * Requestor Privilege Level (RPL); 3 means user mode, 0 - kernel mode.  When
     * we switch privilege levels, the hardware does various
     * checks involving the RPL and the Descriptor Privilege Level
     * (DPL) stored in the descriptors themselves */

#ifdef CONFIG_KSPACE
    env->env_tf.tf_ds = GD_KD;
    env->env_tf.tf_es = GD_KD;
    env->env_tf.tf_ss = GD_KD;
    env->env_tf.tf_cs = GD_KT;

    // LAB 3: Your code here:
    
    static uintptr_t stack_top = 0x2000000;
    env->env_tf.tf_rsp = stack_top - 2 * PAGE_SIZE * (env - envs);
#else
    env->env_tf.tf_ds = GD_UD | 3;
    env->env_tf.tf_es = GD_UD | 3;
    env->env_tf.tf_ss = GD_UD | 3;
    env->env_tf.tf_cs = GD_UT | 3;
    env->env_tf.tf_rsp = USER_STACK_TOP;
#endif

    /* For now init trapframe with IF set */
    env->env_tf.tf_rflags = FL_IF | (type == ENV_TYPE_FS ? FL_IOPL_3 : FL_IOPL_0);

    /* Clear the page fault handler until user installs one. */
    env->env_pgfault_upcall = 0;

    /* Also clear the IPC receiving flag. */
    env->env_ipc_recving = 0;

    /* Commit the allocation */
    env_free_list = env->env_link;
    *newenv_store = env;

    if (trace_envs) cprintf("[%08x] new env %08x\n", curenv ? curenv->env_id : 0, env->env_id);
    return 0;
}

/* Pass the original ELF image to binary/size and bind all the symbols within
 * its loaded address space specified by image_start/image_end.
 * Make sure you understand why you need to check that each binding
 * must be performed within the image_start/image_end range.
 */

static int 
elf_region_check(const uint8_t *binary, size_t size, uint64_t off, uint64_t len, size_t align) {
    if (off > size) 
        return -1;                          /* начало внутри файла */
    if (len > size - off) 
        return -1;                          /* конец внутри файла, без переполнения */
    if (((uintptr_t)binary + off) % align) 
        return -1;                          /* выравнивание */
    
    return 0;
}
/* вписать в переменные программы адреса реальных функций ядра.*/
static int
bind_functions(struct Env *env, uint8_t *binary, size_t size, uintptr_t image_start, uintptr_t image_end) {
    // LAB 3: Your code here:

    /* NOTE: find_function from kdebug.c should be used */

    /* Заголовок ELF уже проверен в load_icode */
    struct Elf *elf = (struct Elf *)binary;

    /* размер записи в таблице заголовков секций совпадает с размером структуры*/
    if (elf->e_shentsize != sizeof(struct Secthdr)) 
        return -E_INVALID_EXE;
    /*таблица в файле и выровнена*/
    /*e_shoff смещение от начала файла таблицы секций, e_shnum сколько в ней записей*/
    if (elf_region_check(binary, size, elf->e_shoff,
                       (uint64_t)elf->e_shnum * sizeof(struct Secthdr),
                       _Alignof(struct Secthdr))<0)
        return -E_INVALID_EXE;
    /*указатель на массив записей section headers.*/
    struct Secthdr *sh = (struct Secthdr *)(binary + elf->e_shoff); /*указатель на тыблицу секций*/
    /*роходим по всем записям таблицы секций*/
    for (size_t i = 0; i < elf->e_shnum; i++) {
        /*пропускаем все что не таблица символов*/
        if (sh[i].sh_type != ELF_SHT_SYMTAB)    
            continue;

        /* Таблица символов */
        /*размер записей совпадает и размер секции делится на размер записи*/
        if (sh[i].sh_entsize != sizeof(struct Elf64_Sym) ||
            sh[i].sh_size % sizeof(struct Elf64_Sym))
            return -E_INVALID_EXE;
        /*вся таблица символов лежит внутри файла*/
        if (elf_region_check(binary, size, sh[i].sh_offset, sh[i].sh_size,
                           _Alignof(struct Elf64_Sym))<0)
            return -E_INVALID_EXE;

        /* Связанная с ней таблица строк и ее индекс не выходит за пределы таблицы секций*/
        if (sh[i].sh_link >= elf->e_shnum)
            return -E_INVALID_EXE;
        /*описание таблицы строк*/
        struct Secthdr *str_sh = &sh[sh[i].sh_link];
        /*SHT_STRTAB — иначе это не таблица строк,  и не пустая желательно*/
        if (str_sh->sh_type != ELF_SHT_STRTAB || str_sh->sh_size == 0)
            return -E_INVALID_EXE;
        /*вся таблица строк лежит внутри файла*/
        if (elf_region_check(binary, size, str_sh->sh_offset, str_sh->sh_size, 1)<0)
            return -E_INVALID_EXE;
        /* туказательна на таблицу строк переводим в в чар чтобы потом читать  посимвольно*/
        const char *strtab = (const char *)(binary + str_sh->sh_offset);    
        /* Последний байт — ноль, значит любая строка внутри таблицы заканчивается внутри неё */
        if (strtab[str_sh->sh_size - 1] != '\0')
            return -E_INVALID_EXE;
         /*binary +(сsh[i].sh_offset-смещение таблицы символов) - адрес первого байта таблицы символов*/
        struct Elf64_Sym *syms = (struct Elf64_Sym *)(binary + sh[i].sh_offset);   
        /*колличество символов в таблице*/
        size_t nsyms = sh[i].sh_size / sizeof(struct Elf64_Sym);    /*сколько записей*/

        for (size_t j = 0; j < nsyms; j++) {
            /*st_info — это один байт, младшие 4 вид, старшие видимость*/
            if (ELF64_ST_BIND(syms[j].st_info) != STB_GLOBAL ||
                ELF64_ST_TYPE(syms[j].st_info) != STT_OBJECT)
                continue;
            /*смещение таблицы строк может выходить за пределы таблицы*/
            if (syms[j].st_name >= str_sh->sh_size)
                continue;

            const char *name = strtab + syms[j].st_name;
            /*ищет в таблице символов ядра функцию с заданным именем и возвращает её адрес.*/
            uintptr_t addr = find_function(name);
            if (!addr)
                continue;
            /*st_value — это адрес переменной в образе программы.*/
            uintptr_t var_addr = syms[j].st_value;

            /*(void (*)(void)) — это тип «указатель на функцию, принимающую ничего (void) 
            *и возвращающую ничего (void)*/
            /* Получили именно указатель на функцию */
            void (*func)(void) = (void (*)(void))addr;

            /* Проверяем только, что запись лежит внутри образа */
            if (var_addr < image_start ||
                var_addr >= image_end ||
                image_end - var_addr < sizeof(func))
                return -E_INVALID_EXE;

            /* Копируем сам указатель на функцию */
            memcpy((void *)var_addr, &func, sizeof(func));
        }
    }
    return 0;
}

/* Set up the initial program binary, stack, and processor flags
 * for a user process.
 * This function is ONLY called during kernel initialization,
 * before running the first environment.
 *
 * This function loads all loadable segments from the ELF binary image
 * into the environment's user memory, starting at the appropriate
 * virtual addresses indicated in the ELF program header.
 * At the same time it clears to zero any portions of these segments
 * that are marked in the program header as being mapped
 * but not actually present in the ELF file - i.e., the program's bss section.
 *
 * All this is very similar to what our boot loader does, except the boot
 * loader also needs to read the code from disk.  Take a look at
 * LoaderPkg/Loader/Bootloader.c to get ideas.
 *
 * Finally, this function maps one page for the program's initial stack.
 *
 * load_icode returns -E_INVALID_EXE if it encounters problems.
 *  - How might load_icode fail?  What might be wrong with the given input?
 *
 * Hints:
 *   Load each program segment into memory
 *   at the address specified in the ELF section header.
 *   You should only load segments with ph->p_type == ELF_PROG_LOAD.
 *   Each segment's address can be found in ph->p_va
 *   and its size in memory can be found in ph->p_memsz.
 *   The ph->p_filesz bytes from the ELF binary, starting at
 *   'binary + ph->p_offset', should be copied to address
 *   ph->p_va.  Any remaining memory bytes should be cleared to zero.
 *   (The ELF header should have ph->p_filesz <= ph->p_memsz.)
 *
 *   All page protection bits should be user read/write for now.
 *   ELF segments are not necessarily page-aligned, but you can
 *   assume for this function that no two segments will touch
 *   the same page.
 *
 *   You must also do something with the program's entry point,
 *   to make sure that the environment starts executing there.
 *   What?  (See env_run() and env_pop_tf() below.) */

/*Функция берёт binary, разбирает ELF-файл, 
 * копирует код и данные программы по нужным адресам и записывает в env_tf.tf_rip точку входа e_entry, 
 * чтобы процесс знал, откуда начинать.*/
static int
load_icode(struct Env *env, uint8_t *binary, size_t size) {
    // LAB 3: Validate and load the ELF image.
    if (binary == NULL)
        return -E_INVALID_EXE;

    /* Check that the ELF header is completely inside the input buffer. */
    if (elf_region_check(binary, size, 0, sizeof(struct Elf),
                         _Alignof(struct Elf)) < 0)
        return -E_INVALID_EXE;

    struct Elf *elf = (struct Elf *)binary;

    if (elf->e_magic != ELF_MAGIC)
        return -E_INVALID_EXE;
    if (elf->e_elf[EI_CLASS] != ELFCLASS64)
        return -E_INVALID_EXE;
    if (elf->e_elf[EI_DATA] != ELFDATA2LSB)
        return -E_INVALID_EXE;
    if (elf->e_elf[EI_VERSION] != EV_CURRENT ||
        elf->e_version != EV_CURRENT)
        return -E_INVALID_EXE;
    if (elf->e_type != ET_EXEC)
        return -E_INVALID_EXE;
    if (elf->e_machine != EM_X86_64)
        return -E_INVALID_EXE;
    if (elf->e_ehsize != sizeof(struct Elf))
        return -E_INVALID_EXE;

    /* Validate the program-header table. */
    if (elf->e_phentsize != sizeof(struct Proghdr))
        return -E_INVALID_EXE;
    if (elf->e_phoff < elf->e_ehsize)
        return -E_INVALID_EXE;
    if (elf_region_check(binary, size, elf->e_phoff,
                         (uint64_t)elf->e_phnum * sizeof(struct Proghdr),
                         _Alignof(struct Proghdr)) < 0)
        return -E_INVALID_EXE;

    struct Proghdr *ph = (struct Proghdr *)(binary + elf->e_phoff);
    uintptr_t image_start = UINTPTR_MAX;
    uintptr_t image_end = 0;

    /* The image must be loaded while its address space is active, because
     * the segment contents are copied to their virtual addresses directly. */
    switch_address_space(&env->address_space);

    for (size_t i = 0; i < elf->e_phnum; i++) {
        if (ph[i].p_type != ELF_PROG_LOAD)
            continue;

        if (ph[i].p_filesz > ph[i].p_memsz)
            return -E_INVALID_EXE;

        /* p_align may be 0 or 1 (no alignment constraint); otherwise it
         * must be a power of two and p_offset/p_va must be congruent. */
        if (ph[i].p_align > 1) {
            if ((ph[i].p_align & (ph[i].p_align - 1)) != 0)
                return -E_INVALID_EXE;
            if (ph[i].p_offset % ph[i].p_align !=
                ph[i].p_va % ph[i].p_align)
                return -E_INVALID_EXE;
        }

        /* File-backed segment bytes must be inside the ELF buffer. */
        if (elf_region_check(binary, size, ph[i].p_offset,
                             ph[i].p_filesz, 1) < 0)
            return -E_INVALID_EXE;

        /* Validate the complete virtual range, not only its first byte. */
        if (ph[i].p_va >= MAX_USER_READABLE ||
            ph[i].p_memsz > UINTPTR_MAX - ph[i].p_va ||
            ph[i].p_memsz > MAX_USER_READABLE - ph[i].p_va)
            return -E_INVALID_EXE;

        uintptr_t segment_end = ph[i].p_va + ph[i].p_memsz;
        uintptr_t map_start = ROUNDDOWN((uintptr_t)ph[i].p_va, PAGE_SIZE);
        uintptr_t map_end = ROUNDUP(segment_end, PAGE_SIZE);
        if (map_end < segment_end || map_end < map_start)
            return -E_INVALID_EXE;

        /* Map all pages touched by this segment into the environment. */
        map_region(&env->address_space, map_start, NULL, 0,
                   map_end - map_start,
                   PROT_RWX | PROT_USER_ | ALLOC_ZERO);

        memcpy((void *)(uintptr_t)ph[i].p_va,
               binary + ph[i].p_offset, ph[i].p_filesz);
        memset((void *)(uintptr_t)(ph[i].p_va + ph[i].p_filesz), 0,
               ph[i].p_memsz - ph[i].p_filesz);

        if (ph[i].p_va < image_start)
            image_start = ph[i].p_va;
        if (segment_end > image_end)
            image_end = segment_end;
    }

    /* At least one loadable segment must exist, and the entry point must
     * point into the loaded image. */
    if (image_start >= image_end ||
        elf->e_entry < image_start || elf->e_entry >= image_end)
        return -E_INVALID_EXE;

    /* Lab 8: create the user stack in this environment's address space. */
    map_region(&env->address_space, USER_STACK_TOP - USER_STACK_SIZE,
               NULL, 0, USER_STACK_SIZE,
               PROT_R | PROT_W | PROT_USER_ | ALLOC_ZERO);

    /* Set the entry point saved in the environment's trap frame. */
    env->env_tf.tf_rip = elf->e_entry;

    /* Lab 10: pass PCIe MMIO region info to the filesystem server. */
    if (env->env_type == ENV_TYPE_FS) {
        /* If we are about to start filesystem server we need to pass
         * information about PCIe MMIO region to it. */
        struct AddressSpace *as = switch_address_space(&env->address_space);
        env->env_tf.tf_rsp = make_fs_args((char *)env->env_tf.tf_rsp);
        switch_address_space(as);
    }

    /* Keep the Lab 3 symbol binding implementation. */
    return bind_functions(env, binary, size, image_start, image_end);
}

/* Allocates a new env with env_alloc, loads the named elf
 * binary into it with load_icode, and sets its env_type.
 * This function is ONLY called during kernel initialization,
 * before running the first user-mode environment.
 * The new env's parent ID is set to 0.
 */
void
env_create(uint8_t *binary, size_t size, enum EnvType type) {

    // LAB 3: Allocate the environment and load the ELF image.
    // LAB 10: Your code here
    struct Env *env;
    int status = env_alloc(&env, 0, type);
    if (status < 0)
        panic("Error. Can't allocate new environment : %i", status);

    status = load_icode(env, binary, size);
    if (status < 0)
        panic("Error. Could not load executable : %i", status);

    // LAB 8: Keep the original kernel-resident binary for user debuginfo.
    env->binary = binary;
}


/* Frees env and all memory it uses */
void
env_free(struct Env *env) {

    /* Note the environment's demise. */
    if (trace_envs) cprintf("[%08x] free env %08x\n", curenv ? curenv->env_id : 0, env->env_id);

#ifndef CONFIG_KSPACE
    /* If freeing the current environment, switch to kern_pgdir
     * before freeing the page directory, just in case the page
     * gets reused. */
    if (&env->address_space == current_space)
        switch_address_space(&kspace);

    static_assert(MAX_USER_ADDRESS % HUGE_PAGE_SIZE == 0, "Misaligned MAX_USER_ADDRESS");
    release_address_space(&env->address_space);
#endif

    /* Return the environment to the free list */
    env->env_status = ENV_FREE;
    env->env_link = env_free_list;
    env_free_list = env;
}

/* Frees environment env
 *
 * If env was the current one, then runs a new environment
 * (and does not return to the caller)
 */
void
env_destroy(struct Env *env) {
    /* Reset the page-fault flag before destroying the environment. In
     * particular, sched_yield() below may never return for curenv. */
    in_page_fault = 0;

    // LAB 10: Your code here

    env->env_status = ENV_DYING;
    env_free(env);
    if (env == curenv)
        sched_yield();
}


#ifdef CONFIG_KSPACE
void
csys_exit(void) {
    if (!curenv) panic("curenv = NULL");
    env_destroy(curenv);
}

void
csys_yield(struct Trapframe *tf) {
    memcpy(&curenv->env_tf, tf, sizeof(struct Trapframe));
    sched_yield();
}
#endif

/* Restores the register values in the Trapframe with the 'ret' instruction.
 * This exits the kernel and starts executing some environment's code.
 *
 * This function does not return.
 */

_Noreturn void
env_pop_tf(struct Trapframe *tf) {
    asm volatile(
            "movq %0, %%rsp\n"
            "movq 0(%%rsp), %%r15\n"
            "movq 8(%%rsp), %%r14\n"
            "movq 16(%%rsp), %%r13\n"
            "movq 24(%%rsp), %%r12\n"
            "movq 32(%%rsp), %%r11\n"
            "movq 40(%%rsp), %%r10\n"
            "movq 48(%%rsp), %%r9\n"
            "movq 56(%%rsp), %%r8\n"
            "movq 64(%%rsp), %%rsi\n"
            "movq 72(%%rsp), %%rdi\n"
            "movq 80(%%rsp), %%rbp\n"
            "movq 88(%%rsp), %%rdx\n"
            "movq 96(%%rsp), %%rcx\n"
            "movq 104(%%rsp), %%rbx\n"
            "movq 112(%%rsp), %%rax\n"
            "movw 120(%%rsp), %%es\n"
            "movw 128(%%rsp), %%ds\n"
            "addq $152,%%rsp\n"
            "iretq" ::"g"(tf)
            : "memory");

    panic("Reached unrecheble\n");
}

/* Context switch from curenv to env.
 * This function does not return.
 *
 * Step 1: If this is a context switch (a new environment is running):
 *       1. Set the current environment (if any) back to
 *          ENV_RUNNABLE if it is ENV_RUNNING (think about
 *          what other states it can be in),
 *       2. Set 'curenv' to the new environment,
 *       3. Set its status to ENV_RUNNING,
 *       4. Update its 'env_runs' counter,
 * Step 2: Use env_pop_tf() to restore the environment's
 *       registers and starting execution of process.

 * Hints:
 *    If this is the first call to env_run, curenv is NULL.
 *
 *    This function loads the new environment's state from
 *    env->env_tf.  Go back through the code you wrote above
 *    and make sure you have set the relevant parts of
 *    env->env_tf to sensible values.
 */
_Noreturn void
env_run(struct Env *env) {
    assert(env);

    if (trace_envs_more) {
        const char *state[] = {"FREE", "DYING", "RUNNABLE", "RUNNING", "NOT_RUNNABLE"};
        if (curenv) cprintf("[%08X] env stopped: %s\n", curenv->env_id, state[curenv->env_status]);
        cprintf("[%08X] env started: %s\n", env->env_id, state[env->env_status]);
    }

    // LAB 3: Mark the previously running environment as runnable.
    if (curenv && curenv->env_status == ENV_RUNNING)
        curenv->env_status = ENV_RUNNABLE;

    if (env->env_status != ENV_RUNNABLE)
        panic("Scheduled process is not runnable");

    curenv = env;
    curenv->env_status = ENV_RUNNING;
    curenv->env_runs++;

    // LAB 8: Switch to this environment's virtual address space.
    switch_address_space(&curenv->address_space);
    env_pop_tf(&curenv->env_tf);
    
    while (1)
        ;
}