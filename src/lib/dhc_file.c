/* SPDX-License-Identifier: MIT */
/**
 * @file dhc_file.c
 * @brief 文件路径、输出提交与公开错误信息。编解码和文件格式见 dhc_stream.c。
 * @author 叶国栋
 * @par 单位
 * 开源软件与实时系统教育部工程研究中心
 */
#ifdef _WIN32
#  ifndef _WIN32_WINNT
#    define _WIN32_WINNT 0x0600
#  endif
#  define _CRT_RAND_S
#endif
#include "dhc.h"
#include <fcntl.h>
#include "dhc_stream.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  include <io.h>
#  include <windows.h>
#else
#  include <sys/stat.h>
#  include <unistd.h>
#endif

#define DHC_STR_VALUE(value) #value
#define DHC_STR(value) DHC_STR_VALUE(value)

const char *dhc_version_string(void)
{
    return DHC_STR(DHC_VERSION_MAJOR) "." DHC_STR(DHC_VERSION_MINOR) "." DHC_STR(DHC_VERSION_PATCH);
}

unsigned dhc_version_number(void)
{
    return DHC_VERSION_NUMBER;
}

const char *dhc_error_string(DhcStatus status)
{
    switch (status) {
        case DHC_OK:                return "Success";
        case DHC_INVALID_ARGUMENT:  return "Invalid paths or input and output are the same file";
        case DHC_IO_ERROR:          return "File I/O error";
        case DHC_RESOURCE_ERROR:    return "Insufficient memory or worker resources";
        case DHC_INVALID_FORMAT:    return "Invalid, truncated or unsupported DHC file";
        case DHC_CHECKSUM_MISMATCH: return "CRC32C mismatch";
        case DHC_SIZE_LIMIT:        return "File exceeds a local size, block count or expansion limit";
        case DHC_ENCODE_ERROR:      return "DHC encoding failed";
        default:                    return "Unknown DHC status";
    }
}

/* 比较打开的输入与目标的文件标识，覆盖相对路径、硬链接等别名。 */
static DhcStatus check_destination(FILE *input, const char *path)
{
#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION a = {0}, b = {0};
    HANDLE source = (HANDLE)_get_osfhandle(_fileno(input));
    HANDLE target = CreateFileA(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (target == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND ? DHC_OK : DHC_IO_ERROR;
    }
    int valid = GetFileInformationByHandle(source, &a) && GetFileInformationByHandle(target, &b);
    CloseHandle(target);
    if (!valid) return DHC_IO_ERROR;
    int same = a.dwVolumeSerialNumber == b.dwVolumeSerialNumber &&
               a.nFileIndexHigh == b.nFileIndexHigh && a.nFileIndexLow == b.nFileIndexLow;
#else
    struct stat a, b;
    if (fstat(fileno(input), &a) != 0) return DHC_IO_ERROR;
    if (stat(path, &b) != 0) return errno == ENOENT ? DHC_OK : DHC_IO_ERROR;
    if (!S_ISREG(b.st_mode)) return DHC_IO_ERROR;
    int same = a.st_dev == b.st_dev && a.st_ino == b.st_ino;
#endif
    return same ? DHC_INVALID_ARGUMENT : DHC_OK;
}

/* 调用方须控制输出目录，避免其他进程同时修改目标路径。
 * 持有临时对象直到 fclose 完成，失败时只清理本次创建的对象。 */
#ifdef _WIN32
typedef struct { HANDLE handle; } Temporary;

static HANDLE create_private_file(const char *name)
{
    /* 禁止从共享目录继承宽松的访问权限。 */
    union { TOKEN_USER user; BYTE bytes[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]; } info;
    union { ACL acl; BYTE bytes[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE]; } permissions;
    HANDLE token;
    DWORD needed;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token)) {
        if (GetLastError() != ERROR_NO_TOKEN ||
            !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return INVALID_HANDLE_VALUE;
    }
    BOOL ok = GetTokenInformation(token, TokenUser, &info, sizeof(info), &needed);
    CloseHandle(token);
    SECURITY_DESCRIPTOR descriptor;
    if (!ok || !InitializeAcl(&permissions.acl, sizeof(permissions), ACL_REVISION) ||
        !AddAccessAllowedAce(&permissions.acl, ACL_REVISION, FILE_ALL_ACCESS, info.user.User.Sid) ||
        !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&descriptor, TRUE, &permissions.acl, FALSE) ||
        !SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
        return INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES sa = {sizeof(sa), &descriptor, FALSE};
    return CreateFileA(name, GENERIC_WRITE | DELETE, 0, &sa, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void discard_file(HANDLE handle)
{
    FILE_DISPOSITION_INFO info = {TRUE};
    SetFileInformationByHandle(handle, FileDispositionInfo, &info, sizeof(info));
    CloseHandle(handle);
}

static FILE *open_temporary(Temporary *tmp, const char *path, char *name, size_t capacity)
{
    /* 由系统解析盘符相对路径及多字节分隔符，临时名不附加到目标文件名。 */
    char *leaf = NULL;
    if (capacity > UINT32_MAX) return NULL;
    DWORD npath = GetFullPathNameA(path, (DWORD)capacity, name, &leaf);
    if (!npath || npath >= capacity || !leaf) return NULL;
    size_t available = capacity - (size_t)(leaf - name);
    for (int i = 0; i < 8; ++i) {
        unsigned a, b, c;
        if (rand_s(&a) || rand_s(&b) || rand_s(&c)) return NULL;
        int n = snprintf(leaf, available, ".dhc-tmp-%08x%08x%08x", a, b, c);
        if (n < 0 || (size_t)n >= available) return NULL;
        HANDLE file = create_private_file(name);
        if (file == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return NULL;
        }
        HANDLE process = GetCurrentProcess();
        if (!DuplicateHandle(process, file, process, &tmp->handle, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            discard_file(file);
            return NULL;
        }
        int fd = _open_osfhandle((intptr_t)file, _O_BINARY | _O_WRONLY | _O_NOINHERIT);
        FILE *out = fd < 0 ? NULL : _fdopen(fd, "wb");
        if (out) return out;
        if (fd < 0) CloseHandle(file);
        else _close(fd);
        discard_file(tmp->handle);
        return NULL;
    }
    return NULL;
}

/* 通过原始文件句柄提交，不在关闭流后按临时路径重新打开。 */
static int publish_file(Temporary *tmp, const char *target)
{
    UINT cp = AreFileApisANSI() ? CP_ACP : CP_OEMCP;
    int chars = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, target, -1, NULL, 0);
    if (chars <= 0 || chars > 32768) return 0;
    WCHAR *path = malloc((size_t)chars * sizeof(*path));
    if (!path) return 0;
    DWORD count = 0;
    if (MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, target, -1, path, chars))
        count = GetFullPathNameW(path, 0, NULL, NULL);
    if (!count || count > 32768) {
        free(path);
        return 0;
    }
    DWORD size = (DWORD)sizeof(FILE_RENAME_INFO) + count * (DWORD)sizeof(WCHAR);
    FILE_RENAME_INFO *info = calloc(1, size);
    DWORD length = info ? GetFullPathNameW(path, count, info->FileName, NULL) : 0;
    free(path);
    if (!length || length >= count) {
        free(info);
        return 0;
    }
    info->ReplaceIfExists = TRUE;
    info->FileNameLength = length * (DWORD)sizeof(WCHAR);
    int ok = SetFileInformationByHandle(tmp->handle, FileRenameInfo, info, size) != 0;
    free(info);
    return ok;
}

static void finish_temporary(Temporary *tmp, int published)
{
    if (published) CloseHandle(tmp->handle);
    else discard_file(tmp->handle);
}
#else
/* 临时文件位于独占的 0700 子目录。提交和清理都相对于打开的目录，
 * 避免在关闭 FILE 后重新解析临时文件所在路径。 */
typedef struct { int dir; const char *name; } Temporary;

static int same_directory(const Temporary *tmp)
{
    struct stat a, b;
    return fstat(tmp->dir, &a) == 0 && lstat(tmp->name, &b) == 0 &&
           a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

static void finish_temporary(Temporary *tmp, int published)
{
    if (!published) unlinkat(tmp->dir, "data", 0);
    if (same_directory(tmp)) rmdir(tmp->name);
    close(tmp->dir);
}

static FILE *open_temporary(Temporary *tmp, const char *path, char *name, size_t capacity)
{
    const char *slash = strrchr(path, '/');
    size_t dir_len = slash ? (size_t)(slash + 1 - path) : 0;
    static const char pattern[] = ".dhc-tmp-XXXXXX";
    if (dir_len > capacity || sizeof(pattern) > capacity - dir_len) return NULL;
    memcpy(name, path, dir_len);
    memcpy(name + dir_len, pattern, sizeof(pattern));
    if (!mkdtemp(name)) return NULL;
    tmp->name = name;
    tmp->dir = open(name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (tmp->dir < 0) {
        rmdir(name);
        return NULL;
    }
    struct stat dir;
    if (fstat(tmp->dir, &dir) != 0 || dir.st_uid != geteuid() ||
        (dir.st_mode & 0077) || !same_directory(tmp)) {
        close(tmp->dir);
        return NULL;
    }
    int fd = openat(tmp->dir, "data", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (same_directory(tmp)) rmdir(name);
        close(tmp->dir);
        return NULL;
    }
    FILE *out = fdopen(fd, "wb");
    if (!out) {
        close(fd);
        finish_temporary(tmp, 0);
    }
    return out;
}

static int publish_file(Temporary *tmp, const char *target)
{
    return renameat(tmp->dir, "data", AT_FDCWD, target) == 0;
}
#endif

typedef DhcStatus (*Codec)(FILE *, FILE *, DhcStats *);

static DhcStatus process_file(const char *source, const char *target,
                              DhcStats *stats, Codec codec)
{
    if (stats) memset(stats, 0, sizeof(*stats));
    if (!source || !*source || !target || !*target || strcmp(source, target) == 0)
        return DHC_INVALID_ARGUMENT;

    FILE *input = fopen(source, "rb");
    if (!input) return DHC_IO_ERROR;
    DhcStatus status = check_destination(input, target);
    if (status != DHC_OK) {
        fclose(input);
        return status;
    }

    Temporary tmp;
    size_t length = strlen(target);
    if (length > SIZE_MAX - 48) {
        fclose(input);
        return DHC_SIZE_LIMIT;
    }
    size_t capacity = length + 48;
#ifdef _WIN32
    if (capacity < MAX_PATH + 48) capacity = MAX_PATH + 48;
#endif
    char *temporary = malloc(capacity);
    FILE *output = temporary ? open_temporary(&tmp, target, temporary, capacity) : NULL;
    if (!output) {
        status = temporary ? DHC_IO_ERROR : DHC_RESOURCE_ERROR;
        free(temporary);
        fclose(input);
        return status;
    }

    DhcStats result = {0};
    status = codec(input, output, &result);
    if (fclose(input) != 0 && status == DHC_OK) status = DHC_IO_ERROR;
    if (fclose(output) != 0 && status == DHC_OK) status = DHC_IO_ERROR;

    /* CRC 和最后一次写入都成功后才替换目标。 */
    if (status == DHC_OK && !publish_file(&tmp, target)) status = DHC_IO_ERROR;
    finish_temporary(&tmp, status == DHC_OK);
    if (status == DHC_OK && stats) *stats = result;
    free(temporary);
    return status;
}

DhcStatus dhc_compress_file(const char *input_path, const char *output_path,
                            DhcStats *stats)
{
    return process_file(input_path, output_path, stats, dhc_encode_stream);
}

DhcStatus dhc_decompress_file(const char *input_path, const char *output_path,
                              DhcStats *stats)
{
    return process_file(input_path, output_path, stats, dhc_decode_stream);
}
