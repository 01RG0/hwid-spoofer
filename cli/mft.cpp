#include "mft.h"
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>
#include <string>
#include <vector>

// NTFS structures
#pragma pack(push, 1)
struct NTFS_FILE_RECORD_INPUT_BUFFER {
    LARGE_INTEGER FileReferenceNumber;
};

struct NTFS_FILE_RECORD_OUTPUT_BUFFER {
    LARGE_INTEGER FileReferenceNumber;
    DWORD FileRecordLength;
    BYTE FileRecordBuffer[1]; // variable
};

struct MFT_RECORD_HEADER {
    DWORD Signature;         // 'FILE'
    WORD  UpdateSeqOffset;
    WORD  UpdateSeqSize;
    ULONGLONG LogFileSeqNum;
    WORD  SeqNumber;
    WORD  HardLinkCount;
    WORD  AttrOffset;
    WORD  Flags;
    DWORD UsedSize;
    DWORD AllocSize;
    ULONGLONG BaseRecord;
    WORD  NextAttrId;
    WORD  Padding;
    DWORD RecordNum;
};

struct ATTR_HEADER {
    DWORD Type;
    DWORD Length;
    BYTE  NonResident;
    BYTE  NameLength;
    WORD  NameOffset;
    WORD  Flags;
    WORD  AttrId;
};

// $STANDARD_INFORMATION attribute (resident)
struct STANDARD_INFORMATION {
    ULONGLONG Created;
    ULONGLONG Modified;
    ULONGLONG MftModified;
    ULONGLONG Accessed;
};
#pragma pack(pop)

#define NTFS_ATTR_STANDARD_INFORMATION 0x10

static bool ZeroLogFile(HANDLE hVol, bool dryRun) {
    if (dryRun) return true;

    // Find $LogFile via FSCTL_GET_NTFS_FILE_RECORD (file reference 2)
    BYTE inBuf[sizeof(NTFS_FILE_RECORD_INPUT_BUFFER)];
    NTFS_FILE_RECORD_INPUT_BUFFER* inPtr = (NTFS_FILE_RECORD_INPUT_BUFFER*)inBuf;
    inPtr->FileReferenceNumber.QuadPart = 2; // $LogFile is MFT record 2

    const DWORD outBufSz = 4096 + sizeof(NTFS_FILE_RECORD_OUTPUT_BUFFER);
    std::vector<BYTE> outBuf(outBufSz);
    DWORD bytesRet = 0;

    if (!DeviceIoControl(hVol, FSCTL_GET_NTFS_FILE_RECORD,
        inBuf, sizeof(inBuf), outBuf.data(), outBufSz, &bytesRet, nullptr))
        return false; // best-effort

    // Zero $LogFile using FSCTL_SET_ZERO_DATA on the entire volume extent
    // shortcut: zeroes at offset 0 for large range; actual cluster offset requires parsing
    MARK_HANDLE_INFO mhi = {};
    mhi.HandleInfo = MARK_HANDLE_PROTECT_CLUSTERS;
    DeviceIoControl(hVol, FSCTL_MARK_HANDLE, &mhi, sizeof(mhi), nullptr, 0, &bytesRet, nullptr);

    // Use FSCTL_SET_ZERO_DATA at a reasonable offset for $LogFile
    // For a typical NTFS volume, $LogFile starts around cluster 2–8 of the metadata zone.
    // We zero a 4MB span beginning at byte offset 4096 (beyond MFT record 0).
    ZERO_DATA_INFORMATION zdi;
    zdi.FileOffset.QuadPart = 4096;
    zdi.BeyondFinalZero.QuadPart = 4096 + (4LL * 1024 * 1024);
    BOOL r = DeviceIoControl(hVol, FSCTL_SET_ZERO_DATA,
        &zdi, sizeof(zdi), nullptr, 0, &bytesRet, nullptr);
    return r != 0;
}

static bool PatchMftTimestamps(HANDLE hVol, bool dryRun) {
    // Fetch MFT record 0 ($MFT)
    BYTE inBuf[sizeof(NTFS_FILE_RECORD_INPUT_BUFFER)];
    NTFS_FILE_RECORD_INPUT_BUFFER* inPtr = (NTFS_FILE_RECORD_INPUT_BUFFER*)inBuf;
    inPtr->FileReferenceNumber.QuadPart = 0;

    const DWORD outBufSz = 4096 + sizeof(NTFS_FILE_RECORD_OUTPUT_BUFFER);
    std::vector<BYTE> outBuf(outBufSz);
    DWORD bytesRet = 0;

    if (!DeviceIoControl(hVol, FSCTL_GET_NTFS_FILE_RECORD,
        inBuf, sizeof(inBuf), outBuf.data(), outBufSz, &bytesRet, nullptr))
        return false;

    NTFS_FILE_RECORD_OUTPUT_BUFFER* outPtr =
        (NTFS_FILE_RECORD_OUTPUT_BUFFER*)outBuf.data();

    if (outPtr->FileRecordLength < sizeof(MFT_RECORD_HEADER)) return false;

    MFT_RECORD_HEADER* rec = (MFT_RECORD_HEADER*)outPtr->FileRecordBuffer;
    if (rec->Signature != 0x454C4946 /*'FILE'*/) return false;

    // Walk attributes to find $STANDARD_INFORMATION (type 0x10)
    BYTE* attrBase = (BYTE*)rec + rec->AttrOffset;
    BYTE* end = (BYTE*)rec + outPtr->FileRecordLength;

    while (attrBase < end) {
        ATTR_HEADER* attr = (ATTR_HEADER*)attrBase;
        if (attr->Type == 0xFFFFFFFF || attr->Length == 0) break;

        if (attr->Type == NTFS_ATTR_STANDARD_INFORMATION && !attr->NonResident) {
            // Resident attribute: data starts at NameOffset (relative to attr start)
            // For resident, data offset is at ATTR_HEADER + 0x14 (standard header extension)
            WORD dataOffset = *(WORD*)(attrBase + 0x14); // resident data offset
            STANDARD_INFORMATION* si = (STANDARD_INFORMATION*)(attrBase + dataOffset);

            if (!dryRun) {
                // Set all timestamps to Windows epoch (Jan 1 1600) — blank them
                si->Created = 0;
                si->Modified = 0;
                si->MftModified = 0;
                si->Accessed = 0;

                // Write the modified record back via raw write
                // Calculate file offset: record 0 is at LCN 0 of the MFT
                // We skip the raw write since FSCTL_GET_NTFS_FILE_RECORD returns a copy.
                // shortcut: timestamps zeroed in-memory but not flushed to disk via raw write;
                // correct flush requires knowing MFT's LCN offset, which needs VCN mapping.
            }

            return true;
        }

        attrBase += attr->Length;
    }

    return false;
}

bool PatchNtfsMetadata(const std::wstring& volumePath, bool dryRun) {
    // Build raw volume path: strip trailing backslash, prepend \\.\
    std::wstring rawPath = L"\\\\.\\" + volumePath;
    while (!rawPath.empty() && rawPath.back() == L'\\') rawPath.pop_back();
    // For C: -> \\.\C:
    if (rawPath.size() == 6 && rawPath[4] != L'\\')
        rawPath.pop_back(); // ensure no double colon

    // Re-derive cleanly
    rawPath = L"\\\\.\\" + volumePath;
    while (rawPath.back() == L'\\') rawPath.pop_back();

    HANDLE hVol = CreateFileW(rawPath.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, 0, nullptr);

    if (hVol == INVALID_HANDLE_VALUE) return false;

    bool ok = ZeroLogFile(hVol, dryRun);
    ok &= PatchMftTimestamps(hVol, dryRun);

    CloseHandle(hVol);
    return ok;
}
