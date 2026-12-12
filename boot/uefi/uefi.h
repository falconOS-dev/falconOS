#pragma once

// Minimal UEFI definitions.  No gnu-efi, no EDK2 headers.
// x86_64 UEFI uses the Microsoft x64 calling convention.

using UINT8 = unsigned char;
using UINT16 = unsigned short;
using UINT32 = unsigned int;
using UINT64 = unsigned long long;
using INT32 = int;
using INT64 = long long;
using UINTN = unsigned long long;
using INTN = long long;
using BOOLEAN = UINT8;
using CHAR16 = char16_t;
using EFI_STATUS = UINTN;
using EFI_HANDLE = void*;
using EFI_PHYSICAL_ADDRESS = UINT64;
using EFI_VIRTUAL_ADDRESS = UINT64;
using EFI_TPL = UINTN;

#define EFIAPI __attribute__((ms_abi))

constexpr EFI_STATUS EFI_SUCCESS = 0;
constexpr EFI_STATUS EFI_LOAD_ERROR = 1;
constexpr EFI_STATUS EFI_INVALID_PARAMETER = 2;
constexpr EFI_STATUS EFI_UNSUPPORTED = 3;
constexpr EFI_STATUS EFI_BAD_BUFFER_SIZE = 4;
constexpr EFI_STATUS EFI_BUFFER_TOO_SMALL = 5;
constexpr EFI_STATUS EFI_NOT_READY = 6;
constexpr EFI_STATUS EFI_DEVICE_ERROR = 7;
constexpr EFI_STATUS EFI_WRITE_PROTECTED = 8;
constexpr EFI_STATUS EFI_OUT_OF_RESOURCES = 9;
constexpr EFI_STATUS EFI_NOT_FOUND = 14;
constexpr EFI_STATUS EFI_ABORTED = 21;
constexpr EFI_STATUS EFI_SECURITY_VIOLATION = 26;

constexpr UINT64 EFI_SYSTEM_TABLE_SIGNATURE = 0x5453595320494249ULL;

inline bool efi_error(EFI_STATUS status) {
    return (status & 0x8000000000000000ULL) != 0;
}

struct EFI_TABLE_HEADER {
    UINT64 Signature;
    UINT32 Revision;
    UINT32 HeaderSize;
    UINT32 CRC32;
    UINT32 Reserved;
};

struct EFI_GUID {
    UINT32 Data1;
    UINT16 Data2;
    UINT16 Data3;
    UINT8 Data4[8];
};

inline bool guid_equal(const EFI_GUID& left, const EFI_GUID& right) {
    if (left.Data1 != right.Data1 || left.Data2 != right.Data2 ||
        left.Data3 != right.Data3) {
        return false;
    }
    for (int i = 0; i < 8; ++i) {
        if (left.Data4[i] != right.Data4[i]) {
            return false;
        }
    }
    return true;
}

struct EFI_MEMORY_DESCRIPTOR {
    UINT32 Type;
    UINT32 Pad;
    EFI_PHYSICAL_ADDRESS PhysicalStart;
    EFI_VIRTUAL_ADDRESS VirtualStart;
    UINT64 NumberOfPages;
    UINT64 Attribute;
};

struct EFI_CONFIGURATION_TABLE {
    EFI_GUID VendorGuid;
    void* VendorTable;
};

struct EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;

using EFI_TEXT_RESET =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, BOOLEAN);
using EFI_TEXT_STRING =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, CHAR16*);
using EFI_TEXT_TEST_STRING =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, CHAR16*);
using EFI_TEXT_QUERY_MODE =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, UINTN, UINTN*, UINTN*);
using EFI_TEXT_SET_MODE =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, UINTN);
using EFI_TEXT_SET_ATTRIBUTE =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, UINTN);
using EFI_TEXT_CLEAR_SCREEN =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*);
using EFI_TEXT_SET_CURSOR_POSITION =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, UINTN, UINTN);
using EFI_TEXT_ENABLE_CURSOR =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL*, BOOLEAN);

struct EFI_SIMPLE_TEXT_OUTPUT_MODE {
    INT32 MaxMode;
    INT32 Mode;
    INT32 Attribute;
    INT32 CursorColumn;
    INT32 CursorRow;
    BOOLEAN CursorVisible;
};

struct EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    EFI_TEXT_RESET Reset;
    EFI_TEXT_STRING OutputString;
    EFI_TEXT_TEST_STRING TestString;
    EFI_TEXT_QUERY_MODE QueryMode;
    EFI_TEXT_SET_MODE SetMode;
    EFI_TEXT_SET_ATTRIBUTE SetAttribute;
    EFI_TEXT_CLEAR_SCREEN ClearScreen;
    EFI_TEXT_SET_CURSOR_POSITION SetCursorPosition;
    EFI_TEXT_ENABLE_CURSOR EnableCursor;
    EFI_SIMPLE_TEXT_OUTPUT_MODE* Mode;
};

enum EFI_ALLOCATE_TYPE : UINT32 {
    AllocateAnyPages = 0,
    AllocateMaxAddress = 1,
    AllocateAddress = 2,
    MaxAllocateType = 3,
};

enum EFI_MEMORY_TYPE : UINT32 {
    EfiReservedMemoryType = 0,
    EfiLoaderCode = 1,
    EfiLoaderData = 2,
    EfiBootServicesCode = 3,
    EfiBootServicesData = 4,
    EfiRuntimeServicesCode = 5,
    EfiRuntimeServicesData = 6,
    EfiConventionalMemory = 7,
    EfiUnusableMemory = 8,
    EfiACPIReclaimMemory = 9,
    EfiACPIMemoryNVS = 10,
    EfiMemoryMappedIO = 11,
    EfiMemoryMappedIOPortSpace = 12,
    EfiPalCode = 13,
    EfiPersistentMemory = 14,
    EfiUnacceptedMemoryType = 15,
    EfiMaxMemoryType = 16,
};

using EFI_ALLOCATE_PAGES = EFI_STATUS(EFIAPI*)(
    EFI_ALLOCATE_TYPE Type, EFI_MEMORY_TYPE MemoryType, UINTN Pages,
    EFI_PHYSICAL_ADDRESS* Memory);
using EFI_FREE_PAGES =
    EFI_STATUS(EFIAPI*)(EFI_PHYSICAL_ADDRESS Memory, UINTN Pages);
using EFI_GET_MEMORY_MAP = EFI_STATUS(EFIAPI*)(
    UINTN* MemoryMapSize, EFI_MEMORY_DESCRIPTOR* MemoryMap, UINTN* MapKey,
    UINTN* DescriptorSize, UINT32* DescriptorVersion);
using EFI_ALLOCATE_POOL =
    EFI_STATUS(EFIAPI*)(EFI_MEMORY_TYPE PoolType, UINTN Size, void** Buffer);
using EFI_FREE_POOL = EFI_STATUS(EFIAPI*)(void* Buffer);
using EFI_HANDLE_PROTOCOL =
    EFI_STATUS(EFIAPI*)(EFI_HANDLE Handle, EFI_GUID* Protocol, void** Interface);
using EFI_LOCATE_PROTOCOL = EFI_STATUS(EFIAPI*)(
    EFI_GUID* Protocol, void* Registration, void** Interface);
using EFI_EXIT_BOOT_SERVICES =
    EFI_STATUS(EFIAPI*)(EFI_HANDLE ImageHandle, UINTN MapKey);
using EFI_STALL = EFI_STATUS(EFIAPI*)(UINTN Microseconds);

struct EFI_DEVICE_PATH_PROTOCOL {
    UINT8 Type;
    UINT8 SubType;
    UINT8 Length[2];  // little-endian, includes this header
};

constexpr UINTN EFI_LOCATE_BY_PROTOCOL = 2;

using EFI_LOCATE_HANDLE_BUFFER = EFI_STATUS(EFIAPI*)(
    UINTN SearchType, EFI_GUID* Protocol, void* SearchKey, UINTN* NoHandles,
    EFI_HANDLE** Buffer);
using EFI_IMAGE_LOAD = EFI_STATUS(EFIAPI*)(
    BOOLEAN BootPolicy, EFI_HANDLE ParentImageHandle,
    EFI_DEVICE_PATH_PROTOCOL* DevicePath, void* SourceBuffer,
    UINTN SourceSize, EFI_HANDLE* ImageHandle);
using EFI_IMAGE_START = EFI_STATUS(EFIAPI*)(
    EFI_HANDLE ImageHandle, UINTN* ExitDataSize, CHAR16** ExitData);
using EFI_SET_WATCHDOG_TIMER = EFI_STATUS(EFIAPI*)(
    UINTN Timeout, UINT64 WatchdogCode, UINTN DataSize,
    CHAR16* WatchdogData);

struct EFI_BOOT_SERVICES {
    EFI_TABLE_HEADER Hdr;

    void* RaiseTPL;
    void* RestoreTPL;
    EFI_ALLOCATE_PAGES AllocatePages;
    EFI_FREE_PAGES FreePages;
    EFI_GET_MEMORY_MAP GetMemoryMap;
    EFI_ALLOCATE_POOL AllocatePool;
    EFI_FREE_POOL FreePool;
    void* CreateEvent;
    void* SetTimer;
    void* WaitForEvent;
    void* SignalEvent;
    void* CloseEvent;
    void* CheckEvent;
    void* InstallProtocolInterface;
    void* ReinstallProtocolInterface;
    void* UninstallProtocolInterface;
    EFI_HANDLE_PROTOCOL HandleProtocol;
    void* Reserved;
    void* RegisterProtocolNotify;
    void* LocateHandle;
    void* LocateDevicePath;
    void* InstallConfigurationTable;
    EFI_IMAGE_LOAD LoadImage;
    EFI_IMAGE_START StartImage;
    void* Exit;
    void* UnloadImage;
    EFI_EXIT_BOOT_SERVICES ExitBootServices;
    void* GetNextMonotonicCount;
    EFI_STALL Stall;
    EFI_SET_WATCHDOG_TIMER SetWatchdogTimer;
    void* ConnectController;
    void* DisconnectController;
    void* OpenProtocol;
    void* CloseProtocol;
    void* OpenProtocolInformation;
    void* ProtocolsPerHandle;
    EFI_LOCATE_HANDLE_BUFFER LocateHandleBuffer;
    EFI_LOCATE_PROTOCOL LocateProtocol;
    void* InstallMultipleProtocolInterfaces;
    void* UninstallMultipleProtocolInterfaces;
    void* CalculateCrc32;
    void* CopyMem;
    void* SetMem;
    void* CreateEventEx;
};

constexpr UINT32 EfiResetCold = 0;
constexpr UINT32 EfiResetWarm = 1;
constexpr UINT32 EfiResetShutdown = 2;
constexpr UINT32 EfiResetPlatformSpecific = 3;

using EFI_RESET_SYSTEM = EFI_STATUS(EFIAPI*)(
    UINT32 ResetType, EFI_STATUS ResetStatus, UINTN DataSize, void* ResetData);

struct EFI_RUNTIME_SERVICES {
    EFI_TABLE_HEADER Hdr;
    void* GetTime;
    void* SetTime;
    void* GetWakeupTime;
    void* SetWakeupTime;
    void* SetVirtualAddressMap;
    void* ConvertPointer;
    void* GetVariable;
    void* GetNextVariableName;
    void* SetVariable;
    void* GetNextHighMonotonicCount;
    EFI_RESET_SYSTEM ResetSystem;
    void* UpdateCapsule;
    void* QueryCapsuleCapabilities;
    void* QueryVariableInfo;
};

struct EFI_INPUT_KEY {
    UINT16 ScanCode;
    CHAR16 UnicodeChar;
};

struct EFI_SIMPLE_TEXT_INPUT_PROTOCOL;
using EFI_INPUT_RESET =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_INPUT_PROTOCOL*, BOOLEAN);
using EFI_INPUT_READ_KEY =
    EFI_STATUS(EFIAPI*)(EFI_SIMPLE_TEXT_INPUT_PROTOCOL*, EFI_INPUT_KEY*);

struct EFI_SIMPLE_TEXT_INPUT_PROTOCOL {
    EFI_INPUT_RESET Reset;
    EFI_INPUT_READ_KEY ReadKeyStroke;
    void* WaitForKey;
};

struct EFI_SYSTEM_TABLE {
    EFI_TABLE_HEADER Hdr;
    CHAR16* FirmwareVendor;
    UINT32 FirmwareRevision;
    EFI_HANDLE ConsoleInHandle;
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL* ConIn;
    EFI_HANDLE ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* ConOut;
    EFI_HANDLE StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL* StdErr;
    EFI_RUNTIME_SERVICES* RuntimeServices;
    EFI_BOOT_SERVICES* BootServices;
    UINTN NumberOfTableEntries;
    EFI_CONFIGURATION_TABLE* ConfigurationTable;
};

// Only the leading fields are used.  The real protocol is larger.
struct EFI_LOADED_IMAGE_PROTOCOL {
    UINT32 Revision;
    EFI_HANDLE ParentHandle;
    EFI_SYSTEM_TABLE* SystemTable;
    EFI_HANDLE DeviceHandle;
};

struct EFI_FILE_PROTOCOL;

using EFI_FILE_OPEN = EFI_STATUS(EFIAPI*)(
    EFI_FILE_PROTOCOL*, EFI_FILE_PROTOCOL**, CHAR16*, UINT64, UINT64);
using EFI_FILE_CLOSE = EFI_STATUS(EFIAPI*)(EFI_FILE_PROTOCOL*);
using EFI_FILE_READ =
    EFI_STATUS(EFIAPI*)(EFI_FILE_PROTOCOL*, UINTN*, void*);
using EFI_FILE_SET_POSITION =
    EFI_STATUS(EFIAPI*)(EFI_FILE_PROTOCOL*, UINT64);

struct EFI_FILE_PROTOCOL {
    UINT64 Revision;
    EFI_FILE_OPEN Open;
    EFI_FILE_CLOSE Close;
    void* Delete;
    EFI_FILE_READ Read;
    void* Write;
    void* GetPosition;
    EFI_FILE_SET_POSITION SetPosition;
    void* GetInfo;
    void* SetInfo;
    void* Flush;
};

struct EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

using EFI_OPEN_VOLUME = EFI_STATUS(EFIAPI*)(
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL*, EFI_FILE_PROTOCOL**);

struct EFI_SIMPLE_FILE_SYSTEM_PROTOCOL {
    UINT64 Revision;
    EFI_OPEN_VOLUME OpenVolume;
};

constexpr UINT64 EFI_FILE_MODE_READ = 0x0000000000000001ULL;

struct EFI_GRAPHICS_OUTPUT_MODE_INFORMATION {
    UINT32 Version;
    UINT32 HorizontalResolution;
    UINT32 VerticalResolution;
    UINT32 PixelFormat;
    UINT32 PixelInformation[4];
    UINT32 PixelsPerScanLine;
};

struct EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE {
    UINT32 MaxMode;
    UINT32 Mode;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION* Info;
    UINTN SizeOfInfo;
    EFI_PHYSICAL_ADDRESS FrameBufferBase;
    UINTN FrameBufferSize;
};

struct EFI_GRAPHICS_OUTPUT_PROTOCOL {
    void* QueryMode;
    void* SetMode;
    void* Blt;
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE* Mode;
};

inline constexpr EFI_GUID EFI_LOADED_IMAGE_PROTOCOL_GUID = {
    0x5B1B31A1, 0x9562, 0x11D2,
    {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
inline constexpr EFI_GUID EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID = {
    0x964E5B22, 0x6459, 0x11D2,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
inline constexpr EFI_GUID EFI_DEVICE_PATH_PROTOCOL_GUID = {
    0x09576E91, 0x6D3F, 0x11D2,
    {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
inline constexpr EFI_GUID EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID = {
    0x9042A9DE, 0x23DC, 0x4A38,
    {0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A}};
inline constexpr EFI_GUID EFI_ACPI_20_TABLE_GUID = {
    0x8868E871, 0xE4F1, 0x11D3,
    {0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81}};
inline constexpr EFI_GUID EFI_ACPI_TABLE_GUID = {
    0xEB9D2D30, 0x2D88, 0x11D3,
    {0x9A, 0x16, 0x00, 0x90, 0x27, 0x3F, 0xC1, 0x4D}};
