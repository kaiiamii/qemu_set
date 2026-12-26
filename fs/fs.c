#include <inc/string.h>
#include <inc/partition.h>

#include "fs.h"

/* Superblock */
struct Super *super;
/* Bitmap blocks mapped in memory */
uint32_t *bitmap;
static uint16_t request_uid;
static uint16_t request_gid;
/****************************************************************
 *                         Super block
 ****************************************************************/

/* Validate the file system super-block. */
void
check_super(void) {
    if (super->s_magic != FS_MAGIC)
        panic("bad file system magic number %08x", super->s_magic);

    if (super->s_nblocks > DISKSIZE / BLKSIZE)
        panic("file system is too large");

    cprintf("superblock is good\n");
}

/****************************************************************
 *                         Free block bitmap
 ****************************************************************/

/* Check to see if the block bitmap indicates that block 'blockno' is free.
 * Return 1 if the block is free, 0 if not. */
bool
block_is_free(blockno_t blockno) {
    if (super == 0 || blockno >= super->s_nblocks) return 0;
    if (TSTBIT(bitmap, blockno)) return 1;
    return 0;
}

/* Mark a block free in the bitmap */
void
free_block(blockno_t blockno) {
    /* Blockno zero is the null pointer of block numbers. */
    if (blockno == 0) panic("attempt to free zero block");
    SETBIT(bitmap, blockno);
}

/* Search the bitmap for a free block and allocate it.  When you
 * allocate a block, immediately flush the changed bitmap block
 * to disk.
 *
 * Return block number allocated on success,
 * 0 if we are out of blocks.
 *
 * Hint: use free_block as an example for manipulating the bitmap. */
blockno_t
alloc_block(void) {
    /* The bitmap consists of one or more blocks.  A single bitmap block
     * contains the in-use bits for BLKBITSIZE blocks.  There are
     * super->s_nblocks blocks in the disk altogether. */

    // LAB 10: Your code here

    for (blockno_t cur_block = 0; cur_block < super->s_nblocks; ++cur_block)
        if (block_is_free(cur_block)) {
            CLRBIT(bitmap, cur_block);
            flush_block(&bitmap[cur_block / 32]);
            return cur_block;
        }

    return 0;
}

/* Validate the file system bitmap.
 *
 * Check that all reserved blocks -- 0, 1, and the bitmap blocks themselves --
 * are all marked as in-use. */
void
check_bitmap(void) {

    /* Make sure all bitmap blocks are marked in-use */
    for (blockno_t i = 0; i * BLKBITSIZE < super->s_nblocks; i++)
        assert(!block_is_free(2 + i));

    /* Make sure the reserved and root blocks are marked in-use. */

    assert(!block_is_free(1));
    assert(!block_is_free(0));

    cprintf("bitmap is good\n");
}

/****************************************************************
 *                    File system structures
 ****************************************************************/

/* Initialize the file system */
void
fs_init(void) {
    static_assert(sizeof(struct File) == 256, "Unsupported file size");

    bc_init();

    /* Set "super" to point to the super block. */
    super = diskaddr(1);
    check_super();

    /* Set "bitmap" to the beginning of the first bitmap block. */
    bitmap = diskaddr(2);

    check_bitmap();
}

/* Find the disk block number slot for the 'filebno'th block in file 'f'.
 * Set '*ppdiskbno' to point to that slot.
 * The slot will be one of the f->f_direct[] entries,
 * or an entry in the indirect block.
 * When 'alloc' is set, this function will allocate an indirect block
 * if necessary.
 *
 * Returns:
 *  0 on success (but note that *ppdiskbno might equal 0).
 *  -E_NOT_FOUND if the function needed to allocate an indirect block, but
 *      alloc was 0.
 *  -E_NO_DISK if there's no space on the disk for an indirect block.
 *  -E_INVAL if filebno is out of range (it's >= NDIRECT + NINDIRECT).
 *
 * Analogy: This is like pgdir_walk for files.
 * Hint: Don't forget to clear any block you allocate. */
int
file_block_walk(struct File *f, blockno_t filebno, blockno_t **ppdiskbno, bool alloc) {
    // LAB 10: Your code here

    if (filebno >= NDIRECT + NINDIRECT)
        return -E_INVAL;

    if (filebno < NDIRECT)
        *ppdiskbno = f->f_direct + filebno;
    else {
        if (!f->f_indirect) {
            if (!alloc)
                return -E_NOT_FOUND;

            blockno_t new_block;
            if (!(new_block = alloc_block()))
                return -E_NO_DISK;

            f->f_indirect = new_block;
            memset(diskaddr(f->f_indirect), 0, BLKSIZE);
        }
        //*ppdiskbno = 0;
        *ppdiskbno = (blockno_t *)diskaddr(f->f_indirect) + filebno - NDIRECT;
    }

    return 0;
}

/* Set *blk to the address in memory where the filebno'th
 * block of file 'f' would be mapped.
 *
 * Returns 0 on success, < 0 on error.  Errors are:
 *  -E_NO_DISK if a block needed to be allocated but the disk is full.
 *  -E_INVAL if filebno is out of range.
 *
 * Hint: Use file_block_walk and alloc_block. */
int
file_get_block(struct File *f, blockno_t filebno, char **blk) {
    // LAB 10: Your code here

    int errno;
    blockno_t *pdiskbno;

    if ((errno = file_block_walk(f, filebno, &pdiskbno, 1)))
        return errno;

    if (!*pdiskbno) {
        blockno_t new_block;
        if (!(new_block = alloc_block()))
            return -E_NO_DISK;
        *pdiskbno = new_block;
    }

    //*blk = 0;
    *blk = (char *)diskaddr(*pdiskbno);

    return 0;
}

/* Try to find a file named "name" in dir.  If so, set *file to it.
 *
 * Returns 0 and sets *file on success, < 0 on error.  Errors are:
 *  -E_NOT_FOUND if the file is not found */
static int
dir_lookup(struct File *dir, const char *name, struct File **file) {
    /* Search dir for name.
     * We maintain the invariant that the size of a directory-file
     * is always a multiple of the file system's block size. */
    assert((dir->f_size % BLKSIZE) == 0);
    blockno_t nblock = dir->f_size / BLKSIZE;
    for (blockno_t i = 0; i < nblock; i++) {
        char *blk;
        int res = file_get_block(dir, i, &blk);
        if (res < 0) return res;

        struct File *f = (struct File *)blk;
        for (blockno_t j = 0; j < BLKFILES; j++)
            if (strcmp(f[j].f_name, name) == 0) {
                *file = &f[j];
                return 0;
            }
    }
    return -E_NOT_FOUND;
}

/* Set *file to point at a free File structure in dir.  The caller is
 * responsible for filling in the File fields. */
static int
dir_alloc_file(struct File *dir, struct File **file) {
    char *blk;

    assert((dir->f_size % BLKSIZE) == 0);
    blockno_t nblock = dir->f_size / BLKSIZE;
    for (blockno_t i = 0; i < nblock; i++) {
        int res = file_get_block(dir, i, &blk);
        if (res < 0) return res;

        struct File *f = (struct File *)blk;
        for (blockno_t j = 0; j < BLKFILES; j++) {
            if (f[j].f_name[0] == '\0') {
                *file = &f[j];
                return 0;
            }
        }
    }
    int res = file_get_block(dir, nblock, &blk);
    if (res < 0) return res;
    memset(blk, 0, BLKSIZE);
    dir->f_size += BLKSIZE;
    *file = (struct File *)blk;
    return 0;
}

/* Skip over slashes. */
static const char *
skip_slash(const char *p) {
    while (*p == '/')
        p++;
    return p;
}

/* Evaluate a path name, starting at the root.
 * On success, set *pf to the file we found
 * and set *pdir to the directory the file is in.
 * If we cannot find the file but find the directory
 * it should be in, set *pdir and copy the final path
 * element into lastelem. */
/* Resolve a path and optionally return its canonical form. */
static int
walk_path_internal(const char *path, struct File **pdir,
                   struct File **pf, char *lastelem,
                   char *resolved) {
    static struct File *ancestors[MAXPATHLEN];

    char name[MAXNAMELEN];
    size_t depth = 0;
    int r;

    if (pdir)
        *pdir = NULL;

    *pf = NULL;

    if (!path || !path[0] ||
        strnlen(path, MAXPATHLEN) >= MAXPATHLEN)
        return -E_BAD_PATH;

    ancestors[0] = &super->s_root;
    path = skip_slash(path);

    while (*path) {
        struct File *dir = ancestors[depth];

        if (dir->f_type != FTYPE_DIR)
            return -E_NOT_FOUND;

        if ((r = check_perm(dir, request_uid,
                            request_gid, PERM_EXEC)) < 0)
            return r;
            
        const char *start = path;

        while (*path && *path != '/')
            path++;

        size_t len = path - start;

        if (len >= MAXNAMELEN)
            return -E_BAD_PATH;

        memcpy(name, start, len);
        name[len] = '\0';

        path = skip_slash(path);

        /* Current directory. */
        if (!strcmp(name, "."))
            continue;

        /* Parent directory. */
        if (!strcmp(name, "..")) {
            if (depth > 0)
                depth--;

            continue;
        }

        struct File *f = NULL;

        if ((r = dir_lookup(dir, name, &f)) < 0) {
            if (r == -E_NOT_FOUND && !*path) {
                if (pdir)
                    *pdir = dir;

                if (lastelem)
                    strcpy(lastelem, name);
            }

            return r;
        }
        if (!f)
            return -E_INVAL;
        ancestors[++depth] = f;
    }

    /* Construct the canonical absolute path. */
    if (resolved) {
        size_t len = 1;

        resolved[0] = '/';
        resolved[1] = '\0';

        for (size_t i = 1; i <= depth; i++) {
            size_t name_len =
                strlen(ancestors[i]->f_name);

            size_t sep = i > 1;

            if (len + sep + name_len >= MAXPATHLEN)
                return -E_BAD_PATH;

            if (sep)
                resolved[len++] = '/';

            memcpy(resolved + len,
                   ancestors[i]->f_name, name_len);

            len += name_len;
            resolved[len] = '\0';
        }
    }

    if (pdir && depth > 0)
        *pdir = ancestors[depth - 1];

    *pf = ancestors[depth];

    return 0;
}

/* Resolve a path using the existing filesystem interface. */
static int
walk_path(const char *path, struct File **pdir,
          struct File **pf, char *lastelem) {
    return walk_path_internal(path, pdir, pf, lastelem, NULL);
}

int
file_resolve_dir(const char *path, char *resolved) {
    struct File *f;

    int r = walk_path_internal(path, NULL, &f, NULL, resolved);

    if (r < 0)
        return r;

    if (f->f_type != FTYPE_DIR)
        return -E_INVAL;

    return 0;
}

/****************************************************************
 *                        File operations
 ****************************************************************/

/* Create "path".  On success set *pf to point at the file and return 0.
 * On error return < 0. */
int
file_create(const char *path, struct File **pf) {
    char name[MAXNAMELEN];
    int res;
    struct File *dir, *filp;

    if (!(res = walk_path(path, &dir, &filp, name))) return -E_FILE_EXISTS;
    if (res != -E_NOT_FOUND || dir == 0) return res;
    if ((res = check_perm(dir, request_uid, request_gid,
                     PERM_WRITE | PERM_EXEC)) < 0)
        return res;
    if ((res = dir_alloc_file(dir, &filp)) < 0) return res;
    memset(filp, 0, sizeof(*filp));
    strcpy(filp->f_name, name);
    filp->f_type = FTYPE_REG;
    *pf = filp;

    filp->f_uid = request_uid;
    filp->f_gid = request_gid;
    filp->f_perm = 0644;

    file_flush(dir);
    return 0;
}

/* function that creates a new directory on the specified path and return 0.
 * On error return < 0. */
int
dir_create(const char *path, struct File **pf) {
    char name[MAXNAMELEN];
    int res;
    struct File *dir, *filp;

    if (!(res = walk_path(path, &dir, &filp, name))) return -E_FILE_EXISTS;
    if (res != -E_NOT_FOUND || dir == 0) return res;

    if ((res = check_perm(dir, request_uid, request_gid,
                     PERM_WRITE | PERM_EXEC)) < 0)
        return res;
    if ((res = dir_alloc_file(dir, &filp)) < 0) return res;
    memset(filp, 0, sizeof(*filp));
    strcpy(filp->f_name, name);
    filp->f_type = FTYPE_DIR;
    *pf = filp;
    filp->f_uid = request_uid;
    filp->f_gid = request_gid;
    filp->f_perm = 0755;

    file_flush(dir);
    return 0;
}

/* Remove an empty directory. */
int
dir_remove(const char *path) {
    struct File *dir = NULL;
    struct File *parent = NULL;

    int res = walk_path(path, &parent, &dir, NULL);
    if (res < 0)
        return res;

    if (!parent || dir == &super->s_root)
        return -E_INVAL;

    if (dir->f_type != FTYPE_DIR)
        return -E_INVAL;

    if ((res = check_perm(parent, request_uid, request_gid,
                          PERM_WRITE | PERM_EXEC)) < 0)
        return res;

    /* Check every directory entry. */
    blockno_t nblocks = dir->f_size / BLKSIZE;

    for (blockno_t i = 0; i < nblocks; i++) {
        char *blk;
        res = file_get_block(dir, i, &blk);

        if (res < 0)
            return res;

        struct File *entries = (struct File *)blk;

        for (blockno_t j = 0; j < BLKFILES; j++) {
            if (entries[j].f_name[0] != '\0')
                return -E_INVAL;
        }
    }

    /* Release the directory's data blocks. */
    res = file_set_size(dir, 0);
    if (res < 0)
        return res;

    /* Mark the directory entry as free. */
    memset(dir, 0, sizeof(*dir));
    flush_block(dir);

    return 0;
}
/* Open "path".  On success set *pf to point at the file and return 0.
 * On error return < 0. */
int
file_open(const char *path, struct File **pf) {
    return walk_path(path, 0, pf, 0);
}

/* Read count bytes from f into buf, starting from seek position
 * offset.  This meant to mimic the standard pread function.
 * Returns the number of bytes read, < 0 on error. */
ssize_t
file_read(struct File *f, void *buf, size_t count, off_t offset) {
    char *blk;

    if (offset >= f->f_size)
        return 0;

    count = MIN(count, f->f_size - offset);

    for (off_t pos = offset; pos < offset + count;) {
        int r = file_get_block(f, pos / BLKSIZE, &blk);
        if (r < 0) return r;

        int bn = MIN(BLKSIZE - pos % BLKSIZE, offset + count - pos);
        memmove(buf, blk + pos % BLKSIZE, bn);
        pos += bn;
        buf += bn;
    }

    return count;
}

/* Write count bytes from buf into f, starting at seek position
 * offset.  This is meant to mimic the standard pwrite function.
 * Extends the file if necessary.
 * Returns the number of bytes written, < 0 on error. */
ssize_t
file_write(struct File *f, const void *buf, size_t count, off_t offset) {
    int res;
    off_t old_size = f->f_size;

    /* Extend file if necessary */
    if (offset + count > f->f_size)
        if ((res = file_set_size(f, offset + count)) < 0) return res;

    for (off_t pos = offset; pos < offset + count;) {
        char *blk;
        if ((res = file_get_block(f, pos / BLKSIZE, &blk)) < 0) {
            file_set_size(f, old_size);
            return res;
        }

        blockno_t bn = MIN(BLKSIZE - pos % BLKSIZE, offset + count - pos);
        memmove(blk + pos % BLKSIZE, buf, bn);
        pos += bn;
        buf += bn;
    }

    return count;
}

/* Remove a block from file f.  If it's not there, just silently succeed.
 * Returns 0 on success, < 0 on error. */
static int
file_free_block(struct File *f, blockno_t filebno) {
    blockno_t *ptr;
    int res = file_block_walk(f, filebno, &ptr, 0);
    if (res < 0) return res;

    if (*ptr) {
        free_block(*ptr);
        *ptr = 0;
    }
    return 0;
}

/* Remove any blocks currently used by file 'f',
 * but not necessary for a file of size 'newsize'.
 * For both the old and new sizes, figure out the number of blocks required,
 * and then clear the blocks from new_nblocks to old_nblocks.
 * If the new_nblocks is no more than NDIRECT, and the indirect block has
 * been allocated (f->f_indirect != 0), then free the indirect block too.
 * (Remember to clear the f->f_indirect pointer so you'll know
 * whether it's valid!)
 * Do not change f->f_size. */
static void
file_truncate_blocks(struct File *f, off_t newsize) {
    blockno_t old_nblocks = CEILDIV(f->f_size, BLKSIZE);
    blockno_t new_nblocks = CEILDIV(newsize, BLKSIZE);
    for (blockno_t bno = new_nblocks; bno < old_nblocks; bno++) {
        int res = file_free_block(f, bno);
        if (res < 0) cprintf("warning: file_free_block: %i", res);
    }

    if (new_nblocks <= NDIRECT && f->f_indirect) {
        free_block(f->f_indirect);
        f->f_indirect = 0;
    }
}

/* Set the size of file f, truncating or extending as necessary. */
int
file_set_size(struct File *f, off_t newsize) {
    if (f->f_size > newsize)
        file_truncate_blocks(f, newsize);
    f->f_size = newsize;
    flush_block(f);
    return 0;
}

int
file_set_perm(struct File *f, uint16_t perm) {
    f->f_perm = perm & PERM_ALL;
    flush_block(f);
    return 0;
}

int
file_set_owner(struct File *f, uint16_t uid, uint16_t gid) {
    f->f_uid = uid;
    f->f_gid = gid;
    flush_block(f);
    return 0;
}

int
check_perm(struct File *f, uint16_t uid,
           uint16_t gid, int need) {
    if (uid == 0)
        return 0;

    uint16_t mask;

    if (uid == f->f_uid) {
        mask = (f->f_perm >> 6) & 0x7;
    } else if (gid == f->f_gid) {
        mask = (f->f_perm >> 3) & 0x7;
    } else {
        mask = f->f_perm & 0x7;
    }

    if ((mask & need) != need)
        return -E_NO_PERM;

    return 0;
}


void
fs_set_credentials(uint16_t uid, uint16_t gid) {
    request_uid = uid;
    request_gid = gid;
}
/* Flush the contents and metadata of file f out to disk.
 * Loop over all the blocks in file.
 * Translate the file block number into a disk block number
 * and then check whether that disk block is dirty.  If so, write it out. */
void
file_flush(struct File *f) {
    blockno_t *pdiskbno;


    for (blockno_t i = 0; i < CEILDIV(f->f_size, BLKSIZE); i++) {
        if (file_block_walk(f, i, &pdiskbno, 0) < 0 ||
            pdiskbno == NULL || *pdiskbno == 0)
            continue;
        flush_block(diskaddr(*pdiskbno));
    }
    if (f->f_indirect)
        flush_block(diskaddr(f->f_indirect));
    flush_block(f);
}

/* Sync the entire file system.  A big hammer. */
void
fs_sync(void) {
    for (int i = 1; i < super->s_nblocks; i++) {
        flush_block(diskaddr(i));
    }
}
