/*
 * Darwin probe interposer for Roblox Studio.
 *
 * Studio's static-initialisation path builds a table out of an anonymous
 * mapping: it asks for the page size, rounds a length up to a page boundary,
 * maps the memory, and then makes it read-write with mprotect.  The Android
 * port of that path fails, so this library records the arguments and results
 * of those calls on a real Mac, together with the address inside Studio that
 * made them.
 *
 * Addresses are printed as virtual addresses in Studio's own image, whose
 * __TEXT segment starts at 0x100000000, so they can be compared directly with
 * the addresses the port uses.
 *
 * Build:
 *   clang -dynamiclib -O2 -o probe.dylib probe/interpose.c
 *
 * Run:
 *   DYLD_INSERT_LIBRARIES=$PWD/probe.dylib \
 *     Studio.app/Contents/MacOS/RobloxStudio
 *
 * The log is written to /tmp/studio-darwin-probe.log.  Only calls made from
 * Studio's own image are recorded; dyld and libsystem calls are ignored.
 */
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>

#define STUDIO_TEXT_VMADDR 0x100000000ULL
#define STUDIO_IMAGE_LIMIT 0x10000000ULL
#define PROBE_LOG_PATH "/tmp/studio-darwin-probe.log"

static int probe_fd = -1;
static int probe_fd_ready = 0;

static void probe_open_log(void) {
  if (probe_fd_ready) return;
  probe_fd_ready = 1;
  probe_fd = open(PROBE_LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (probe_fd < 0) probe_fd = 2;
}

static char *append_text(char *cursor, const char *text) {
  while (*text) *cursor++ = *text++;
  return cursor;
}

static char *append_hex(char *cursor, unsigned long long value,
                        int minimum_digits) {
  char digits[16];
  int count = 0;
  do {
    int nibble = (int)(value & 0xf);
    digits[count++] = (char)(nibble < 10 ? '0' + nibble : 'a' + nibble - 10);
    value >>= 4;
  } while (value != 0 || count < minimum_digits);
  while (count > 0) *cursor++ = digits[--count];
  return cursor;
}

static char *append_signed(char *cursor, long long value) {
  char digits[20];
  int count = 0;
  if (value < 0) {
    *cursor++ = '-';
    value = -value;
  }
  do {
    digits[count++] = (char)('0' + (int)(value % 10));
    value /= 10;
  } while (value != 0);
  while (count > 0) *cursor++ = digits[--count];
  return cursor;
}

static void probe_emit(const char *start, const char *end) {
  probe_open_log();
  if (end > start) {
    ssize_t written = write(probe_fd, start, (size_t)(end - start));
    (void)written;
  }
}

/* Translate a return address into a virtual address in Studio's image.
   Returns 1 when the address really belongs to that image. */
static int studio_address(void *return_address, unsigned long long *result) {
  uintptr_t slide = (uintptr_t)_dyld_get_image_vmaddr_slide(0);
  uintptr_t base = (uintptr_t)STUDIO_TEXT_VMADDR + slide;
  uintptr_t address = (uintptr_t)return_address;
  if (address < base) return 0;
  uintptr_t offset = address - base;
  if (offset >= (uintptr_t)STUDIO_IMAGE_LIMIT) return 0;
  *result = (unsigned long long)STUDIO_TEXT_VMADDR + (unsigned long long)offset;
  return 1;
}

#define DYLD_INTERPOSE(replacement, replacee)                                \
  __attribute__((used)) static struct {                                      \
    const void *replacement;                                                 \
    const void *replacee;                                                    \
  } _interpose_##replacee                                                    \
      __attribute__((section("__DATA,__interpose"))) = {                     \
          (const void *)(unsigned long)&replacement,                         \
          (const void *)(unsigned long)&replacee};

/* ---- mmap ---------------------------------------------------------------- */

static void *(*real_mmap)(void *, size_t, int, int, int, off_t);

static void *probe_mmap(void *address, size_t length, int protection,
                        int flags, int descriptor, off_t offset) {
  if (!real_mmap) {
    real_mmap = (void *(*)(void *, size_t, int, int, int, off_t))
        dlsym(RTLD_NEXT, "mmap");
  }
  void *result = real_mmap
                     ? real_mmap(address, length, protection, flags,
                                 descriptor, offset)
                     : (void *)-1;
  unsigned long long site;
  if (studio_address(__builtin_return_address(0), &site)) {
    char buffer[320];
    char *cursor = buffer;
    cursor = append_text(cursor, "mmap ");
    cursor = append_hex(cursor, site, 1);
    cursor = append_text(cursor, " addr=");
    cursor = append_hex(cursor, (unsigned long long)(uintptr_t)address, 1);
    cursor = append_text(cursor, " len=");
    cursor = append_hex(cursor, (unsigned long long)length, 1);
    cursor = append_text(cursor, " prot=");
    cursor = append_hex(cursor, (unsigned long long)(unsigned int)protection, 1);
    cursor = append_text(cursor, " flags=");
    cursor = append_hex(cursor, (unsigned long long)(unsigned int)flags, 1);
    cursor = append_text(cursor, " fd=");
    cursor = append_signed(cursor, (long long)descriptor);
    cursor = append_text(cursor, " off=");
    cursor = append_hex(cursor, (unsigned long long)offset, 1);
    cursor = append_text(cursor, " -> ");
    cursor = append_hex(cursor, (unsigned long long)(uintptr_t)result, 1);
    cursor = append_text(cursor, "\n");
    probe_emit(buffer, cursor);
  }
  return result;
}

DYLD_INTERPOSE(probe_mmap, mmap)

/* ---- mprotect ------------------------------------------------------------ */

static int (*real_mprotect)(void *, size_t, int);

static int probe_mprotect(void *address, size_t length, int protection) {
  if (!real_mprotect) {
    real_mprotect = (int (*)(void *, size_t, int))dlsym(RTLD_NEXT, "mprotect");
  }
  int result = real_mprotect ? real_mprotect(address, length, protection) : -1;
  unsigned long long site;
  if (studio_address(__builtin_return_address(0), &site)) {
    char buffer[224];
    char *cursor = buffer;
    cursor = append_text(cursor, "mprotect ");
    cursor = append_hex(cursor, site, 1);
    cursor = append_text(cursor, " addr=");
    cursor = append_hex(cursor, (unsigned long long)(uintptr_t)address, 1);
    cursor = append_text(cursor, " len=");
    cursor = append_hex(cursor, (unsigned long long)length, 1);
    cursor = append_text(cursor, " prot=");
    cursor = append_hex(cursor, (unsigned long long)(unsigned int)protection, 1);
    cursor = append_text(cursor, " -> ");
    cursor = append_signed(cursor, (long long)result);
    cursor = append_text(cursor, "\n");
    probe_emit(buffer, cursor);
  }
  return result;
}

DYLD_INTERPOSE(probe_mprotect, mprotect)

/* ---- munmap -------------------------------------------------------------- */

static int (*real_munmap)(void *, size_t);

static int probe_munmap(void *address, size_t length) {
  if (!real_munmap) {
    real_munmap = (int (*)(void *, size_t))dlsym(RTLD_NEXT, "munmap");
  }
  int result = real_munmap ? real_munmap(address, length) : -1;
  unsigned long long site;
  if (studio_address(__builtin_return_address(0), &site)) {
    char buffer[192];
    char *cursor = buffer;
    cursor = append_text(cursor, "munmap ");
    cursor = append_hex(cursor, site, 1);
    cursor = append_text(cursor, " addr=");
    cursor = append_hex(cursor, (unsigned long long)(uintptr_t)address, 1);
    cursor = append_text(cursor, " len=");
    cursor = append_hex(cursor, (unsigned long long)length, 1);
    cursor = append_text(cursor, " -> ");
    cursor = append_signed(cursor, (long long)result);
    cursor = append_text(cursor, "\n");
    probe_emit(buffer, cursor);
  }
  return result;
}

DYLD_INTERPOSE(probe_munmap, munmap)

/* ---- sysconf ------------------------------------------------------------- */

static long (*real_sysconf)(int);

static long probe_sysconf(int name) {
  if (!real_sysconf) {
    real_sysconf = (long (*)(int))dlsym(RTLD_NEXT, "sysconf");
  }
  long result = real_sysconf ? real_sysconf(name) : -1;
  unsigned long long site;
  if (studio_address(__builtin_return_address(0), &site)) {
    char buffer[192];
    char *cursor = buffer;
    cursor = append_text(cursor, "sysconf ");
    cursor = append_hex(cursor, site, 1);
    cursor = append_text(cursor, " name=");
    cursor = append_signed(cursor, (long long)name);
    cursor = append_text(cursor, " -> ");
    cursor = append_signed(cursor, (long long)result);
    cursor = append_text(cursor, "\n");
    probe_emit(buffer, cursor);
  }
  return result;
}

DYLD_INTERPOSE(probe_sysconf, sysconf)
