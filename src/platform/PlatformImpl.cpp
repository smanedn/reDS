#include "Platform.h"
#include "SPI_Firmware.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace reDS
{
// Hooked by Emulator to persist battery saves and stop notifications
using SaveWriteCallback = std::function<void(const uint8_t* data, uint32_t len, uint32_t offset, uint32_t writelen)>;
using StopCallback = std::function<void(int reason)>;
using MicReadCallback = std::function<int(int16_t* data, int maxSamples)>;

static std::mutex g_platformHookMutex;
static SaveWriteCallback g_ndsSaveCb;
static StopCallback g_stopCb;
static MicReadCallback g_micReadCb;

void SetPlatformSaveCallback(SaveWriteCallback cb)
{
    std::lock_guard<std::mutex> lock(g_platformHookMutex);
    g_ndsSaveCb = std::move(cb);
}

void SetPlatformStopCallback(StopCallback cb)
{
    std::lock_guard<std::mutex> lock(g_platformHookMutex);
    g_stopCb = std::move(cb);
}

void SetPlatformMicCallback(MicReadCallback cb)
{
    std::lock_guard<std::mutex> lock(g_platformHookMutex);
    g_micReadCb = std::move(cb);
}
} // namespace reDS

namespace melonDS::Platform
{

struct FileHandle
{
    FILE* fp = nullptr;
};

struct Thread
{
    std::thread handle;
};

struct Semaphore
{
    std::mutex mutex;
    std::condition_variable cv;
    int count = 0;
};

struct Mutex
{
    std::mutex mutex;
};

struct AACDecoder
{
    int dummy = 0;
};

struct DynamicLibrary
{
#ifdef _WIN32
    HMODULE handle = nullptr;
#else
    void* handle = nullptr;
#endif
};

namespace
{
#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    return w;
}

std::string GetExeDir()
{
    wchar_t buf[MAX_PATH * 2]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0) return ".";
    std::filesystem::path p(buf);
    return p.parent_path().u8string().empty() ? "." : p.parent_path().string();
}
#endif

std::string FileModeToStr(FileMode mode)
{
    bool read = (mode & FileMode::Read) != 0;
    bool write = (mode & FileMode::Write) != 0;
    bool preserve = (mode & FileMode::Preserve) != 0;
    bool append = (mode & FileMode::Append) != 0;
    bool text = (mode & FileMode::Text) != 0;

    std::string m;
    if (append)
        m = read ? "a+" : "a";
    else if (write && !read)
        m = preserve ? "r+" : "w";
    else if (read && write)
        m = preserve ? "r+" : "w+";
    else
        m = "r";

    if (!text) m += "b";
    return m;
}
} // namespace

void SignalStop(StopReason reason, void* /*userdata*/)
{
    reDS::StopCallback cb;
    {
        std::lock_guard<std::mutex> lock(reDS::g_platformHookMutex);
        cb = reDS::g_stopCb;
    }
    if (cb) cb(static_cast<int>(reason));
}

std::string GetLocalFilePath(const std::string& filename)
{
    namespace fs = std::filesystem;
    fs::path p(filename);
    if (p.is_absolute()) return filename;
    if (fs::exists(p)) return p.string();
#ifdef _WIN32
    fs::path exeLocal = fs::path(GetExeDir()) / p;
    if (fs::exists(exeLocal)) return exeLocal.string();
    return exeLocal.string();
#else
    return filename;
#endif
}

FileHandle* OpenFile(const std::string& path, FileMode mode)
{
    if (mode == FileMode::None) return nullptr;

    bool noCreate = (mode & FileMode::NoCreate) != 0;
    if (noCreate && !FileExists(path)) return nullptr;

    std::string modeStr = FileModeToStr(mode);

#ifdef _WIN32
    std::wstring wpath = Utf8ToWide(path);
    std::wstring wmode(modeStr.begin(), modeStr.end());
    FILE* fp = _wfopen(wpath.c_str(), wmode.c_str());
    if (!fp && (mode & FileMode::Write) && (mode & FileMode::Preserve) && !noCreate)
    {
        std::wstring fallback = (mode & FileMode::Text) ? L"w+" : L"w+b";
        fp = _wfopen(wpath.c_str(), fallback.c_str());
    }
#else
    FILE* fp = fopen(path.c_str(), modeStr.c_str());
#endif
    if (!fp) return nullptr;
    return new FileHandle{fp};
}

FileHandle* OpenLocalFile(const std::string& path, FileMode mode)
{
    return OpenFile(GetLocalFilePath(path), mode);
}

bool FileExists(const std::string& name)
{
    std::error_code ec;
    return std::filesystem::exists(std::filesystem::u8path(name), ec);
}

bool LocalFileExists(const std::string& name)
{
    return FileExists(GetLocalFilePath(name));
}

bool CheckFileWritable(const std::string& filepath)
{
    FileHandle* f = OpenFile(filepath, static_cast<FileMode>(FileMode::Write | FileMode::Preserve));
    if (!f) return false;
    CloseFile(f);
    return true;
}

bool CheckLocalFileWritable(const std::string& filepath)
{
    return CheckFileWritable(GetLocalFilePath(filepath));
}

bool CloseFile(FileHandle* file)
{
    if (!file) return false;
    int res = file->fp ? fclose(file->fp) : 0;
    delete file;
    return res == 0;
}

bool IsEndOfFile(FileHandle* file)
{
    return !file || !file->fp || feof(file->fp) != 0;
}

bool FileReadLine(char* str, int count, FileHandle* file)
{
    if (!file || !file->fp) return false;
    return fgets(str, count, file->fp) != nullptr;
}

u64 FilePosition(FileHandle* file)
{
    if (!file || !file->fp) return 0;
#ifdef _WIN32
    return static_cast<u64>(_ftelli64(file->fp));
#else
    return static_cast<u64>(ftell(file->fp));
#endif
}

bool FileSeek(FileHandle* file, s64 offset, FileSeekOrigin origin)
{
    if (!file || !file->fp) return false;
    int whence = SEEK_SET;
    if (origin == FileSeekOrigin::Current) whence = SEEK_CUR;
    else if (origin == FileSeekOrigin::End) whence = SEEK_END;
#ifdef _WIN32
    return _fseeki64(file->fp, offset, whence) == 0;
#else
    return fseek(file->fp, static_cast<long>(offset), whence) == 0;
#endif
}

void FileRewind(FileHandle* file)
{
    if (file && file->fp) rewind(file->fp);
}

u64 FileRead(void* data, u64 size, u64 count, FileHandle* file)
{
    if (!file || !file->fp) return 0;
    return fread(data, static_cast<size_t>(size), static_cast<size_t>(count), file->fp);
}

bool FileFlush(FileHandle* file)
{
    if (!file || !file->fp) return false;
    return fflush(file->fp) == 0;
}

u64 FileWrite(const void* data, u64 size, u64 count, FileHandle* file)
{
    if (!file || !file->fp) return 0;
    return fwrite(data, static_cast<size_t>(size), static_cast<size_t>(count), file->fp);
}

u64 FileWriteFormatted(FileHandle* file, const char* fmt, ...)
{
    if (!file || !file->fp) return 0;
    va_list args;
    va_start(args, fmt);
    int res = vfprintf(file->fp, fmt, args);
    va_end(args);
    return res > 0 ? static_cast<u64>(res) : 0;
}

u64 FileLength(FileHandle* file)
{
    if (!file || !file->fp) return 0;
    u64 pos = FilePosition(file);
    FileSeek(file, 0, FileSeekOrigin::End);
    u64 len = FilePosition(file);
    FileSeek(file, static_cast<s64>(pos), FileSeekOrigin::Start);
    return len;
}

void Log(LogLevel level, const char* fmt, ...)
{
    if (level == LogLevel::Debug) return;
    const char* prefix = "[melonDS] ";
    if (level == LogLevel::Warn) prefix = "[melonDS WARN] ";
    else if (level == LogLevel::Error) prefix = "[melonDS ERR] ";
    fprintf(stderr, "%s", prefix);
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}

Thread* Thread_Create(std::function<void()> func)
{
    auto* t = new Thread();
    t->handle = std::thread(std::move(func));
    return t;
}

void Thread_Free(Thread* thread)
{
    if (!thread) return;
    if (thread->handle.joinable()) thread->handle.join();
    delete thread;
}

void Thread_Wait(Thread* thread)
{
    if (thread && thread->handle.joinable())
        thread->handle.join();
}

Semaphore* Semaphore_Create()
{
    return new Semaphore();
}

void Semaphore_Free(Semaphore* sema)
{
    delete sema;
}

void Semaphore_Reset(Semaphore* sema)
{
    if (!sema) return;
    std::lock_guard<std::mutex> lock(sema->mutex);
    sema->count = 0;
}

void Semaphore_Wait(Semaphore* sema)
{
    if (!sema) return;
    std::unique_lock<std::mutex> lock(sema->mutex);
    sema->cv.wait(lock, [&] { return sema->count > 0; });
    --sema->count;
}

bool Semaphore_TryWait(Semaphore* sema, int timeout_ms)
{
    if (!sema) return false;
    std::unique_lock<std::mutex> lock(sema->mutex);
    if (timeout_ms <= 0)
    {
        if (sema->count > 0) { --sema->count; return true; }
        return false;
    }
    bool ok = sema->cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] { return sema->count > 0; });
    if (ok) --sema->count;
    return ok;
}

void Semaphore_Post(Semaphore* sema, int count)
{
    if (!sema || count <= 0) return;
    {
        std::lock_guard<std::mutex> lock(sema->mutex);
        sema->count += count;
    }
    if (count == 1) sema->cv.notify_one();
    else sema->cv.notify_all();
}

Mutex* Mutex_Create()
{
    return new Mutex();
}

void Mutex_Free(Mutex* mutex)
{
    delete mutex;
}

void Mutex_Lock(Mutex* mutex)
{
    if (mutex) mutex->mutex.lock();
}

void Mutex_Unlock(Mutex* mutex)
{
    if (mutex) mutex->mutex.unlock();
}

bool Mutex_TryLock(Mutex* mutex)
{
    return mutex ? mutex->mutex.try_lock() : false;
}

void Sleep(u64 usecs)
{
    std::this_thread::sleep_for(std::chrono::microseconds(usecs));
}

u64 GetMSCount()
{
    using namespace std::chrono;
    return static_cast<u64>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

u64 GetUSCount()
{
    using namespace std::chrono;
    return static_cast<u64>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

void WriteNDSSave(const u8* savedata, u32 savelen, u32 writeoffset, u32 writelen, void* /*userdata*/)
{
    reDS::SaveWriteCallback cb;
    {
        std::lock_guard<std::mutex> lock(reDS::g_platformHookMutex);
        cb = reDS::g_ndsSaveCb;
    }
    if (cb) cb(savedata, savelen, writeoffset, writelen);
}

void WriteGBASave(const u8*, u32, u32, u32, void*) {}
void WriteFirmware(const Firmware&, u32, u32, void*) {}
void WriteDateTime(int, int, int, int, int, int, void*) {}

void MP_Begin(void*) {}
void MP_End(void*) {}
int MP_SendPacket(u8*, int, u64, void*) { return 0; }
int MP_RecvPacket(u8*, u64*, void*) { return 0; }
int MP_SendCmd(u8*, int, u64, void*) { return 0; }
int MP_SendReply(u8*, int, u64, u16, void*) { return 0; }
int MP_SendAck(u8*, int, u64, void*) { return 0; }
int MP_RecvHostPacket(u8*, u64*, void*) { return 0; }
u16 MP_RecvReplies(u8*, u64, u16, void*) { return 0; }

int Net_SendPacket(u8*, int, void*) { return 0; }
int Net_RecvPacket(u8*, void*) { return 0; }

void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32* frame, int width, int height, bool, void*)
{
    if (frame) memset(frame, 0, static_cast<size_t>(width) * height * 4);
}

void Mic_Start(void*) {}
void Mic_Stop(void*) {}
int Mic_ReadInput(s16* data, int maxlength, void* /*userdata*/)
{
    reDS::MicReadCallback cb;
    {
        std::lock_guard<std::mutex> lock(reDS::g_platformHookMutex);
        cb = reDS::g_micReadCb;
    }
    if (cb) return cb(data, maxlength);
    if (data && maxlength > 0) memset(data, 0, static_cast<size_t>(maxlength) * sizeof(s16));
    return 0;
}

AACDecoder* AAC_Init() { return nullptr; }
void AAC_DeInit(AACDecoder* dec) { delete dec; }
bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }

bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32, void*) {}
void Addon_RumbleStop(void*) {}
float Addon_MotionQuery(MotionQueryType, void*) { return 0.0f; }

DynamicLibrary* DynamicLibrary_Load(const char* lib)
{
#ifdef _WIN32
    HMODULE h = LoadLibraryA(lib);
    return h ? new DynamicLibrary{h} : nullptr;
#else
    (void)lib;
    return nullptr;
#endif
}

void DynamicLibrary_Unload(DynamicLibrary* lib)
{
    if (!lib) return;
#ifdef _WIN32
    if (lib->handle) FreeLibrary(lib->handle);
#endif
    delete lib;
}

void* DynamicLibrary_LoadFunction(DynamicLibrary* lib, const char* name)
{
    if (!lib || !lib->handle) return nullptr;
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(lib->handle, name));
#else
    (void)name;
    return nullptr;
#endif
}

} // namespace melonDS::Platform
