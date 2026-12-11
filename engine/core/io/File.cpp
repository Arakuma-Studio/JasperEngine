//
// Inspired by work of Jari Komppa in SoLoud audio engine
// https://sol.gfxile.net/soloud/file.html
// Modified by Eduardo Doria.
//

// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "File.h"

#include "System.h"
#include "StrippedAssets.h"
#include "watch/SharedFileReader.h"

using namespace jasperengine;

File::File(){
    fileHandle = NULL;
}

File::File(FILE *fp) {
    this->fileHandle = fp;
}

File::File(const char *aFilename, bool write){
    fileHandle = NULL;   // open() leaves it untouched on an invalid filename
    open(aFilename, write);
}

File::File(const File& f){
    this->fileHandle = f.fileHandle;
}

File& File::operator = ( const File& f ){
    this->fileHandle = f.fileHandle;

    return *this;
}

File::~File() {
    if (fileHandle)
        close();
}

int File::eof() {
    return feof(fileHandle);
}

unsigned int File::read(unsigned char *aDst, unsigned int aBytes) {
    return (unsigned int)fread(aDst, 1, aBytes, fileHandle);
}

unsigned int File::write(unsigned char *aSrc, unsigned int aBytes){
    unsigned int r = (unsigned int)fwrite(aSrc, 1, aBytes, fileHandle);
    System::instance().syncFileSystem();
    return r;
}

unsigned int File::length() {
    int pos = ftell(fileHandle);
    fseek(fileHandle, 0, SEEK_END);
    int len = ftell(fileHandle);
    fseek(fileHandle, pos, SEEK_SET);
    return len;
}

void File::seek(int aOffset) {
    fseek(fileHandle, aOffset, SEEK_SET);
}

unsigned int File::pos() {
    return ftell(fileHandle);
}

FILE *File::getFilePtr() {
    return fileHandle;
}

unsigned int File::open(const char *aFilename, bool write){
    if (!aFilename)
        return FileErrors::INVALID_PARAMETER;
    std::string systemPath = FileData::getSystemPath(aFilename);
    if (!write){
#ifdef _WIN32
        // shares delete too, so another program's safe-save (rename over the file) does not
        // fail while this read is open (S05 R17)
        fileHandle = SharedFileReader::openStream(systemPath.c_str());
        if (!fileHandle)
#endif
        fileHandle = System::instance().platformFopen(systemPath.c_str(), "rb");
    }else{
        fileHandle = System::instance().platformFopen(systemPath.c_str(), "w+b");
    }
    if (!fileHandle){
        // a Development Build names the setting that left the file out (S98 REQ-10)
        if (!write) StrippedAssets::explainMissing(aFilename);
        return FileErrors::FILE_NOT_FOUND;
    }
    // editor Play: a file a build would leave out (scene-check-presets-build-content R14); the
    // check first, so a player (never checking) builds no string per open
    if (!write && StrippedAssets::checking()) StrippedAssets::noteLoad(aFilename);
    return FileErrors::FILEDATA_OK;
}

void File::flush(){
    fflush(fileHandle);
}

void File::close(){
    // idempotent: an explicit close() followed by the destructor must not fclose twice
    if (fileHandle){
        fclose(fileHandle);
        fileHandle = NULL;
    }
}
