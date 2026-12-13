/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
// Modified 2025-2026 by Olcay Seygan for Zero Hour Reforged; see the git history.

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

//----------------------------------------------------------------------------
//                                                                          
//                       Westwood Studios Pacific.                          
//                                                                          
//                       Confidential Information                           
//                Copyright (C) 2001 - All Rights Reserved                  
//                                                                          
//----------------------------------------------------------------------------
//
// Project:   Generals
//
// Module:    Game Engine Common
//
// File name: ArchiveFileSystem.cpp
//
// Created:   11/26/01 TR
//
//----------------------------------------------------------------------------

//----------------------------------------------------------------------------
//         Includes                                                      
//----------------------------------------------------------------------------

#include <algorithm>
#include "PreRTS.h"
#include "Common/ArchiveFile.h"
#include "Common/HDPackSelection.h"
#include "Common/ModManager.h"
#include "Common/ModProfile.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/AsciiString.h"
#include "Common/file.h"
#include "Common/PerfTimer.h"
#include "Common/RAMFile.h"
#ifdef ZH_PORTRAIT_SDL
#include <SDL3/SDL_surface.h>
#elif defined(_WIN32)
#include <wincodec.h>
#endif

#ifdef _INTERNAL
// for occasional debugging...
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

//----------------------------------------------------------------------------
//         Externals                                                     
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Defines                                                         
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Private Types                                                     
//----------------------------------------------------------------------------


//----------------------------------------------------------------------------
//         Private Data                                                     
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Public Data                                                      
//----------------------------------------------------------------------------

ArchiveFileSystem *TheArchiveFileSystem = NULL;


//----------------------------------------------------------------------------
//         Private Prototypes                                               
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Private Functions                                               
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Public Functions                                                
//----------------------------------------------------------------------------

//------------------------------------------------------
// ArchivedFileInfo
//------------------------------------------------------
ArchiveFileSystem::ArchiveFileSystem() : m_hdPortraitArchive(NULL), m_hdPackSelection(HDPacks::None)
{
}

ArchiveFileSystem::~ArchiveFileSystem() 
{
	ArchiveFileMap::iterator iter = m_archiveFileMap.begin();
	while (iter != m_archiveFileMap.end()) {
		ArchiveFile *file = iter->second;
		if (file != NULL) {
			delete file;
			file = NULL;
		}
		iter++;
	}
}

static const char *archiveBaseName(const AsciiString &path)
{
	const char *name = path.str();
	for (const char *c = name; *c; ++c) {
		if (*c == '\\' || *c == '/') {
			name = c + 1;
		}
	}
	return name;
}

static Int reforgedMountRank(const AsciiString &path)
{
	static const char *const baseArt[] = { "ReforgedTextures.big", "ReforgedNormals.big", "ReforgedTerrain.big" };
	const char *name = archiveBaseName(path);
	for (Int i = 0; i < (Int)(sizeof(baseArt) / sizeof(baseArt[0])); ++i) {
		if (strcasecmp(name, baseArt[i]) == 0) {
			return i;
		}
	}
	return (Int)(sizeof(baseArt) / sizeof(baseArt[0]));
}

Bool ArchiveFileSystem::reforgedMountsBefore(const AsciiString& a, const AsciiString& b)
{
	const Int ra = reforgedMountRank(a), rb = reforgedMountRank(b);
	if (ra != rb) {
		return ra < rb;
	}
	const Int byName = strcasecmp(archiveBaseName(a), archiveBaseName(b));
	if (byName != 0) {
		return byName < 0;
	}
	return strcmp(a.str(), b.str()) < 0;	// the same name in two folders: still one fixed order
}

Bool ArchiveFileSystem::isReforgedBaseArt(const AsciiString& path)
{
	return reforgedMountRank(path) < reforgedMountRank(AsciiString::TheEmptyString);
}

Bool ArchiveFileSystem::reforgedArchiveWanted(const AsciiString& path, unsigned selectedPacks)
{
	return (HDPacks::archivePack(path.str()) & selectedPacks) != 0;
}

Bool ArchiveFileSystem::isForkArchive(const AsciiString& path)
{
	return HDPacks::archivePack(path.str()) != HDPacks::None;
}

Bool ArchiveFileSystem::isArchiveAllowed(const AsciiString& path) const
{
	return HDPacks::archiveAllowed(path.str(), m_hdPackSelection);
}

namespace {
const char *const HD_PORTRAIT_PREFIX = "__modernized_portrait__";

const char *portraitLeaf(const char *path)
{
	const char *leaf = path;
	for (const char *p = path; p && *p; ++p)
		if (*p == '/' || *p == '\\') leaf = p + 1;
	return leaf;
}

AsciiString portraitArchiveMember(const char *path)
{
	if (!ArchiveFileSystem::isHDPortraitFile(path)) return AsciiString::TheEmptyString;
	const char *name = portraitLeaf(path) + strlen(HD_PORTRAIT_PREFIX);
	const size_t length = strlen(name);
	if (length <= 4 || length >= 132 || strcasecmp(name + length - 4, ".tga") != 0)
		return AsciiString::TheEmptyString; // a private .dds probe never falls through to loose files
	for (size_t i = 0; i < length - 4; ++i) {
		const unsigned char c = name[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
			return AsciiString::TheEmptyString;
	}
	if (strstr(name, "..")) return AsciiString::TheEmptyString;
	AsciiString member;
	member.format("Art\\Textures\\HDPortrait_%s", name);
	return member;
}
// Read compressed payloads only from the explicitly mounted portrait archive. The bound is
// independent of claimed dimensions, so a malformed member cannot request an arbitrary allocation.
Bool readPortraitJPEG(ArchiveFile *archive, const AsciiString &member, std::vector<unsigned char> &bytes)
{
	FileInfo info;
	if (!archive->getFileInfo(member, &info) || info.sizeHigh != 0 ||
		info.sizeLow < 4 || info.sizeLow > 64 * 1024 * 1024) return FALSE;
	// The ordinary BIG reader eagerly allocates the member. Stream it so the size bound is
	// enforced before any payload allocation; streaming reads hold the archive's seek/read lock.
	File *file = archive->openFile(member.str(), File::READ | File::BINARY | File::STREAMING);
	if (!file) return FALSE;
	const Int size = file->size();
	Bool valid = size >= 4 && size <= 64 * 1024 * 1024;
	if (valid) {
		bytes.resize(size);
		valid = file->read(bytes.data(), size) == size;
	}
	file->close();
	return valid;
}

// Restrict the packaged format to baseline, 8-bit, one interleaved scan. In particular, do not
// trust just SOF dimensions: reject incomplete segments/scans and missing EOI before decoding.
Bool portraitJPEGDimensions(const std::vector<unsigned char> &bytes, Int &width, Int &height)
{
	if (bytes.size() < 4 || bytes[0] != 0xff || bytes[1] != 0xd8) return FALSE;
	Bool frame = FALSE, quantization = FALSE, huffman = FALSE;
	unsigned components = 0;
	for (size_t pos = 2; pos < bytes.size();) {
		if (bytes[pos++] != 0xff) return FALSE;
		while (pos < bytes.size() && bytes[pos] == 0xff) ++pos;
		if (pos == bytes.size()) return FALSE;
		const unsigned marker = bytes[pos++];
		if (marker == 0 || marker == 0xd8 || marker == 0xd9 || (marker >= 0xd0 && marker <= 0xd7)) return FALSE;
		if (pos + 2 > bytes.size()) return FALSE;
		const size_t length = (bytes[pos] << 8) | bytes[pos + 1];
		if (length < 2 || length > bytes.size() - pos) return FALSE;
		const size_t end = pos + length;
		if (marker == 0xc0) {
			if (frame || length < 8 || bytes[pos + 2] != 8) return FALSE;
			height = (bytes[pos + 3] << 8) | bytes[pos + 4];
			width = (bytes[pos + 5] << 8) | bytes[pos + 6];
			components = bytes[pos + 7];
			if ((components != 1 && components != 3) || length != 8 + 3 * components ||
				width <= 0 || height <= 0 || width > 4096 || height > 4096) return FALSE;
			frame = TRUE;
		} else if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4) {
			return FALSE; // progressive, arithmetic, lossless and extension frames are not packaged
		} else if (marker == 0xdb) quantization = TRUE;
		else if (marker == 0xc4) huffman = TRUE;
		else if (marker == 0xda) {
			if (!frame || !quantization || !huffman || length != 6 + 2 * components ||
				bytes[pos + 2] != components || bytes[end - 3] != 0 || bytes[end - 2] != 63 || bytes[end - 1] != 0)
				return FALSE;
			// Entropy bytes may contain escaped FF and restart markers. Anything else must be
			// the final EOI; a later frame cannot quietly change the validated dimensions.
			for (size_t scan = end; scan < bytes.size();) {
				if (bytes[scan++] != 0xff) continue;
				while (scan < bytes.size() && bytes[scan] == 0xff) ++scan;
				if (scan == bytes.size()) return FALSE;
				const unsigned code = bytes[scan++];
				if (code == 0 || (code >= 0xd0 && code <= 0xd7)) continue;
				return code == 0xd9 && scan == bytes.size() && scan > end + 2;
			}
			return FALSE;
		}
		pos = end;
	}
	return FALSE;
}

Bool decodePortraitPixels(const std::vector<unsigned char> &jpeg, Int width, Int height, unsigned char *pixels)
{
#ifdef ZH_PORTRAIT_SDL
	return SDL_ConvertPixels(width, height, SDL_PIXELFORMAT_MJPG, jpeg.data(), (Int)jpeg.size(),
		SDL_PIXELFORMAT_BGR24, pixels, width * 3);
#elif defined(_WIN32)
	// The native Windows ARM renderer has no SDL dependency. WIC is supplied by the Windows SDK.
	const HRESULT initialized = CoInitializeEx(NULL, COINIT_MULTITHREADED);
	if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return FALSE;
	IWICImagingFactory *factory = NULL;
	IWICStream *stream = NULL;
	IWICBitmapDecoder *decoder = NULL;
	IWICBitmapFrameDecode *frame = NULL;
	IWICFormatConverter *converter = NULL;
	HRESULT result = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
		IID_IWICImagingFactory, reinterpret_cast<void **>(&factory));
	if (SUCCEEDED(result)) result = factory->CreateStream(&stream);
	if (SUCCEEDED(result)) result = stream->InitializeFromMemory(const_cast<BYTE *>(jpeg.data()), (DWORD)jpeg.size());
	if (SUCCEEDED(result)) result = factory->CreateDecoderFromStream(stream, NULL, WICDecodeMetadataCacheOnLoad, &decoder);
	if (SUCCEEDED(result)) result = decoder->GetFrame(0, &frame);
	UINT decodedWidth = 0, decodedHeight = 0;
	if (SUCCEEDED(result)) result = frame->GetSize(&decodedWidth, &decodedHeight);
	if (SUCCEEDED(result) && (decodedWidth != (UINT)width || decodedHeight != (UINT)height)) result = E_FAIL;
	if (SUCCEEDED(result)) result = factory->CreateFormatConverter(&converter);
	if (SUCCEEDED(result)) result = converter->Initialize(frame, GUID_WICPixelFormat24bppBGR,
		WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
	if (SUCCEEDED(result)) result = converter->CopyPixels(NULL, width * 3, width * height * 3, pixels);
	if (converter) converter->Release();
	if (frame) frame->Release();
	if (decoder) decoder->Release();
	if (stream) stream->Release();
	if (factory) factory->Release();
	if (SUCCEEDED(initialized)) CoUninitialize();
	return SUCCEEDED(result);
#else
	return FALSE;
#endif
}

AsciiString portraitJPEGMember(const AsciiString &tga)
{
	AsciiString jpeg;
	jpeg.format("%.*s.jpg", tga.getLength() - 4, tga.str());
	jpeg.toLower();
	return jpeg;
}

}

Bool ArchiveFileSystem::isHDPortraitArchive(const AsciiString& filename)
{
	return strcasecmp(portraitLeaf(filename.str()), "modernizedimageportraits.big") == 0;
}

Bool ArchiveFileSystem::isHDPortraitFile(const char *filename)
{
	return filename && strncasecmp(portraitLeaf(filename), HD_PORTRAIT_PREFIX, strlen(HD_PORTRAIT_PREFIX)) == 0;
}

void ArchiveFileSystem::mountHDPortraitArchive(ArchiveFile *archive, const AsciiString& filename)
{
	if (!archive || m_hdPortraitArchive || !isHDPortraitArchive(filename)) return;
	std::lock_guard<std::mutex> lock(m_hdPortraitLock);
	m_hdPortraitMetadata.clear();
	m_hdPortraitPendingMember.clear();
	std::vector<unsigned char>().swap(m_hdPortraitPendingTGA);
	m_hdPortraitArchive = archive;
	m_archiveFileMap[filename] = archive; // lifetime only: never load its members into the ordinary tree
}

Bool ArchiveFileSystem::getHDPortraitJPEGMetadata(const AsciiString &member, HDPortraitMetadata &metadata) const
{
	const auto cached = m_hdPortraitMetadata.find(member);
	if (cached != m_hdPortraitMetadata.end()) { metadata = cached->second; return metadata.valid; }
	std::vector<unsigned char> jpeg;
	metadata.valid = readPortraitJPEG(m_hdPortraitArchive, member, jpeg) &&
		portraitJPEGDimensions(jpeg, metadata.width, metadata.height);
	m_hdPortraitMetadata[member] = metadata;
	return metadata.valid;
}

Bool ArchiveFileSystem::decodeHDPortraitJPEG(const AsciiString &member, HDPortraitMetadata &metadata,
	std::vector<unsigned char> &tga)
{
	std::vector<unsigned char> jpeg;
	Int width = 0, height = 0;
	if (!readPortraitJPEG(m_hdPortraitArchive, member, jpeg) ||
		!portraitJPEGDimensions(jpeg, width, height) || width != metadata.width || height != metadata.height)
		metadata.valid = FALSE;
	if (metadata.valid) {
		tga.assign(18 + width * height * 3, 0);
		tga[2] = 2; tga[12] = width & 255; tga[13] = width >> 8;
		tga[14] = height & 255; tga[15] = height >> 8; tga[16] = 24;
		// JPEG and the GPU use top-down rows. TextureLoader toggles this bit before Targa::Load.
		tga[17] = 0x20;
		metadata.valid = decodePortraitPixels(jpeg, width, height, tga.data() + 18);
	}
	metadata.decoded = TRUE;
	m_hdPortraitMetadata[member] = metadata;
	if (!metadata.valid) tga.clear();
	return metadata.valid;
}

File *ArchiveFileSystem::openHDPortraitFile(const char *filename)
{
	const AsciiString member = portraitArchiveMember(filename);
	if (!m_hdPortraitArchive || member.isEmpty()) return NULL;
	FileInfo info;
	if (m_hdPortraitArchive->getFileInfo(member, &info))
		return m_hdPortraitArchive->openFile(member.str(), File::READ | File::BINARY);
	const AsciiString jpeg = portraitJPEGMember(member);
	std::lock_guard<std::mutex> lock(m_hdPortraitLock);
	HDPortraitMetadata metadata;
	if (!getHDPortraitJPEGMetadata(jpeg, metadata)) return NULL;
	std::vector<unsigned char> tga;
	if (m_hdPortraitPendingMember == jpeg && !m_hdPortraitPendingTGA.empty()) {
		tga.swap(m_hdPortraitPendingTGA);
		m_hdPortraitPendingMember.clear();
	} else if (!decodeHDPortraitJPEG(jpeg, metadata, tga)) return NULL;
	RAMFile *file = newInstance(RAMFile);
	if (!file->openFromMemory(reinterpret_cast<const char *>(tga.data()), (Int)tga.size(), AsciiString(filename))) {
		file->deleteInstance(); return NULL;
	}
	file->deleteOnClose();
	return file;
}

Bool ArchiveFileSystem::getHDPortraitFileInfo(const char *filename, FileInfo *info) const
{
	const AsciiString member = portraitArchiveMember(filename);
	if (!info || !m_hdPortraitArchive || member.isEmpty()) return FALSE;
	if (m_hdPortraitArchive->getFileInfo(member, info)) return TRUE;
	std::lock_guard<std::mutex> lock(m_hdPortraitLock);
	HDPortraitMetadata metadata;
	if (!getHDPortraitJPEGMetadata(portraitJPEGMember(member), metadata)) return FALSE;
	memset(info, 0, sizeof(*info));
	info->sizeLow = 18 + metadata.width * metadata.height * 3;
	return TRUE;
}

Bool ArchiveFileSystem::getHDPortraitDimensions(const char *filename, Int &width, Int &height)
{
	const AsciiString member = portraitArchiveMember(filename);
	if (!m_hdPortraitArchive || member.isEmpty()) return FALSE;
	FileInfo info;
	if (m_hdPortraitArchive->getFileInfo(member, &info)) {
		File *file = m_hdPortraitArchive->openFile(member.str(), File::READ | File::BINARY);
		if (!file) return FALSE;
		unsigned char header[18];
		const Int bytes = file->size(), read = file->read(header, sizeof(header));
		file->close();
		if (read != sizeof(header) || header[1] != 0 || header[2] != 2 ||
			(header[16] != 24 && header[16] != 32) || (header[17] & 0xc0) ||
			(header[17] & 15) > header[16] - 24) return FALSE;
		width = header[12] | (header[13] << 8); height = header[14] | (header[15] << 8);
		return width > 0 && height > 0 && width <= 4096 && height <= 4096 &&
			bytes >= 18 + header[0] + width * height * (header[16] / 8);
	}
	const AsciiString jpeg = portraitJPEGMember(member);
	std::lock_guard<std::mutex> lock(m_hdPortraitLock);
	HDPortraitMetadata metadata;
	if (!getHDPortraitJPEGMetadata(jpeg, metadata)) return FALSE;
	if (!metadata.decoded) {
		std::vector<unsigned char>().swap(m_hdPortraitPendingTGA);
		m_hdPortraitPendingMember.clear();
		if (!decodeHDPortraitJPEG(jpeg, metadata, m_hdPortraitPendingTGA)) return FALSE;
		m_hdPortraitPendingMember = jpeg;
	}
	width = metadata.width; height = metadata.height;
	return TRUE;
}

void ArchiveFileSystem::mountOverRetail(ArchiveFile *archiveFile, const AsciiString& archiveFilename)
{
	if (!isArchiveAllowed(archiveFilename)) return;
	loadIntoDirectoryTree(archiveFile, archiveFilename, TRUE);
	m_archiveFileMap[archiveFilename] = archiveFile;
}

AsciiString ArchiveFileSystem::getRetailArchiveFilenameForFile(const AsciiString& filename) const
{
	AsciiString model = filename;
	model.toLower();
	ArchivedFileLocationMap::const_iterator it = m_retailModels.find(model);
	return it != m_retailModels.end() ? it->second : getArchiveFilenameForFile(filename);
}

File * ArchiveFileSystem::openRetailFile(const AsciiString& filename)
{
	const AsciiString archiveFilename = getRetailArchiveFilenameForFile(filename);
	ArchiveFileMap::iterator it = m_archiveFileMap.find(archiveFilename);
	return it != m_archiveFileMap.end() ? it->second->openFile(filename.str(), File::READ) : NULL;
}

/// The name of a .tga or .dds asked for in a folder named Textures, lower case and without its
/// extension; empty for anything else.  The W3D loader tries a .dds before the .tga a model names,
/// so the extension cannot tell one texture from another.
static std::string textureStem(const char *filename)
{
	const char *leaf = filename, *parent = NULL;
	for (const char *c = filename; *c; ++c) {
		if (*c == '\\' || *c == '/') {
			parent = leaf;
			leaf = c + 1;
		}
	}
	const char *dot = strrchr(leaf, '.');
	if (parent == NULL || dot == NULL || leaf - parent != 9 || strncasecmp(parent, "textures", 8) != 0
		|| (strcasecmp(dot, ".tga") != 0 && strcasecmp(dot, ".dds") != 0)) {
		return std::string();
	}
	std::string stem(leaf, dot);
	for (size_t i = 0; i < stem.size(); ++i) {
		stem[i] = (char)tolower((unsigned char)stem[i]);
	}
	return stem;
}

Bool ArchiveFileSystem::isRetailTexture(const Char *filename) const
{
	if (m_retailTextures.empty()) {
		return FALSE;
	}
	const std::string stem = textureStem(filename);
	return !stem.empty() && m_retailTextures.count(stem) != 0;
}

void ArchiveFileSystem::keepRetailTextures()
{
	static const char ART_TEXTURES[] = "art\\textures\\";
	static const char *const holders[] = { "Textures.big", "TexturesZH.big", "Patch.big", "PatchZH.big" };

	// What EA ships, path by path: Art\Textures from its texture and patch archives, Data\<language>\
	// Art\Textures from <language>.big and <language>ZH.big for a language EA shipped (so W3DEnglishZH.big
	// is no language archive).  A Zero Hour archive counts beside the exe, a base game one in the base
	// game's folder, or beside the exe when the base game was found there (m_baseGameDirectory empty): a
	// stray English.big beside a Steam install's exe is nobody's.  Where two hold a path, a Zero Hour
	// archive over a base game one and then the first by name, the order the plain mount gives them.
	// ponytail: archive names and folders, not contents, say what is EA's; an edited TexturesZH.big, or a
	// stray in a folder that holds the base game beside the exe, passes as retail.
	std::map<std::string, AsciiString> shipped;
	for (Int zeroHour = 1; zeroHour >= 0; --zeroHour) {
		for (ArchiveFileMap::const_iterator it = m_archiveFileMap.begin(); it != m_archiveFileMap.end(); ++it) {
			const char *name = archiveBaseName(it->first);
			const size_t length = strlen(name);
			const Bool zh = length >= 6 && strcasecmp(name + length - 6, "ZH.big") == 0;
			if (zh != (zeroHour != 0) || length < 4 || strcasecmp(name + length - 4, ".big") != 0) {
				continue;
			}
			const Bool besideExe = name == it->first.str();
			const Bool inBaseGame = !m_baseGameDirectory.isEmpty()
				&& strncasecmp(it->first.str(), m_baseGameDirectory.str(), m_baseGameDirectory.getLength()) == 0;
			if ((zh || m_baseGameDirectory.isEmpty()) ? !besideExe : !inBaseGame) {
				continue;
			}
			AsciiString directory = ART_TEXTURES;
			Bool holder = FALSE;
			for (Int i = 0; i < (Int)(sizeof(holders) / sizeof(holders[0])); ++i) {
				holder = holder || strcasecmp(name, holders[i]) == 0;
			}
			if (!holder) {
				const std::string language(name, length - (zh ? 6 : 4));
				if (!FileSystem::isRetailLanguage(language.c_str())) {
					continue;
				}
				directory.format("data\\%s\\%s", language.c_str(), ART_TEXTURES);
			}
			FilenameList files;
			it->second->getFileListInDirectory(AsciiString(""), directory, AsciiString("*"), files, FALSE);
			for (FilenameListIter f = files.begin(); f != files.end(); ++f) {
				AsciiString path = *f;
				path.toLower();
				shipped.insert(std::make_pair(std::string(path.str()), it->first));
			}
		}
	}
	m_retailTextures.clear();
	for (std::map<std::string, AsciiString>::const_iterator it = shipped.begin(); it != shipped.end(); ++it) {
		m_retailTextures.insert(textureStem(it->first.c_str()));
	}
	m_retailTextures.erase(std::string());

	// Every texture folder in the tree: Art\Textures and each Data\<x>\Art\Textures.
	std::vector< std::pair<std::string, ArchivedDirectoryInfo *> > folders;
	ArchivedDirectoryInfoMap::iterator art = m_rootDirectory.m_directories.find("art");
	if (art != m_rootDirectory.m_directories.end()) {
		ArchivedDirectoryInfoMap::iterator textures = art->second.m_directories.find("textures");
		if (textures != art->second.m_directories.end()) {
			folders.push_back(std::make_pair(std::string(ART_TEXTURES), &textures->second));
		}
	}
	ArchivedDirectoryInfoMap::iterator data = m_rootDirectory.m_directories.find("data");
	if (data != m_rootDirectory.m_directories.end()) {
		for (ArchivedDirectoryInfoMap::iterator x = data->second.m_directories.begin(); x != data->second.m_directories.end(); ++x) {
			ArchivedDirectoryInfoMap::iterator xart = x->second.m_directories.find("art");
			if (xart == x->second.m_directories.end()) {
				continue;
			}
			ArchivedDirectoryInfoMap::iterator textures = xart->second.m_directories.find("textures");
			if (textures != xart->second.m_directories.end()) {
				folders.push_back(std::make_pair("data\\" + std::string(x->first.str()) + "\\" + ART_TEXTURES, &textures->second));
			}
		}
	}

	for (size_t i = 0; i < folders.size(); ++i) {
		ArchivedFileLocationMap &files = folders[i].second->m_files;
		for (ArchivedFileLocationMap::iterator it = files.begin(); it != files.end(); ) {
			const std::string path = folders[i].first + it->first.str();
			std::map<std::string, AsciiString>::const_iterator own = shipped.find(path);
			if (own != shipped.end()) {
				if (own->second != it->second) {
					DEBUG_LOG(("ArchiveFileSystem::keepRetailTextures - %s from %s, not %s\n", path.c_str(), own->second.str(), it->second.str()));
					it->second = own->second;
				}
				++it;
			} else if (m_retailTextures.count(textureStem(path.c_str())) != 0) {
				DEBUG_LOG(("ArchiveFileSystem::keepRetailTextures - %s in %s dropped, a retail texture's name\n", path.c_str(), it->second.str()));
				files.erase(it++);
			} else {
				++it;
			}
		}
	}
	DEBUG_LOG(("ArchiveFileSystem::keepRetailTextures - %d retail texture names\n", (Int)m_retailTextures.size()));
}

void ArchiveFileSystem::loadIntoDirectoryTree(const ArchiveFile *archiveFile, const AsciiString& archiveFilename, Bool overwrite)
{
	if (isHDPortraitArchive(archiveFilename)) return; // only the explicit private mount may expose portraits
	if (!isArchiveAllowed(archiveFilename)) return;
	const Bool artOnly = isForkArchive(archiveFilename);
	const auto &mounted = Mods::current().archives;
	const bool mod = Mods::active() && std::find(mounted.begin(), mounted.end(), archiveFilename.str()) != mounted.end();

	FilenameList filenameList;

	archiveFile->getFileListInDirectory(AsciiString(""), AsciiString(""), AsciiString("*"), filenameList, TRUE);

	FilenameListIter it = filenameList.begin();

	while (it != filenameList.end()) {
		// add this filename to the directory tree.
		AsciiString path = *it;
		path.toLower();
		// Mount only files exposed by the validated index. This also preserves
		// the native menu when a mod ships an incompatible skirmish layout.
		if (mod && !Mods::current().members.count(Mods::key(path.str()))) {
			++it;
			continue;
		}
		if (artOnly) {
			// Optional artwork must never supply gameplay INIs, scripts, maps or layouts. Language
			// archives may carry Data/<language>/Art as well as the ordinary Art root.
			std::string member(path.str());
			std::replace(member.begin(), member.end(), '\\', '/');
			Bool artRoot = member.compare(0, 4, "art/") == 0;
			if (member.compare(0, 5, "data/") == 0) {
				const size_t languageEnd = member.find('/', 5);
				artRoot = languageEnd != std::string::npos && languageEnd > 5
					&& member.compare(languageEnd + 1, 4, "art/") == 0;
			}
			const size_t dot = member.rfind('.');
			const std::string extension = dot == std::string::npos ? "" : member.substr(dot);
			if (!artRoot || member.find("/../") != std::string::npos || member.find("/./") != std::string::npos
				|| (extension != ".w3d" && extension != ".dds" && extension != ".tga" && extension != ".bmp" && extension != ".png")) {
				++it;
				continue;
			}
		}
		AsciiString token;
		AsciiString debugpath;

		ArchivedDirectoryInfo *dirInfo = &m_rootDirectory;

		Bool infoInPath;
		infoInPath = path.nextToken(&token, "\\/");

		while (infoInPath && (!token.find('.') || path.find('.'))) {
			ArchivedDirectoryInfoMap::iterator tempiter = dirInfo->m_directories.find(token);
			if (tempiter == dirInfo->m_directories.end()) 
			{
				dirInfo->m_directories[token].clear();
				dirInfo->m_directories[token].m_directoryName = token;
			}

			dirInfo = &(dirInfo->m_directories[token]);
			debugpath.concat(token);
			debugpath.concat('\\');
			infoInPath = path.nextToken(&token, "\\/");
		}

		// token is the filename, and dirInfo is the directory that this file is in.
		if (dirInfo->m_files.find(token) == dirInfo->m_files.end() || overwrite) {
			// Shared with direct archive mounts: CRCs always resolve the retail model,
			// even when a selected pack arrived outside the normal ordered startup pass.
			if (artOnly) {
				AsciiString model = debugpath;
				model.concat(token);
				if (model.endsWith(".w3d") && m_retailModels.find(model) == m_retailModels.end())
					m_retailModels[model] = getArchiveFilenameForFile(model);
			}
			AsciiString path2;
			path2 = debugpath;
			path2.concat(token);
//			DEBUG_LOG(("ArchiveFileSystem::loadIntoDirectoryTree - adding file %s, archived in %s\n", path2.str(), archiveFilename.str()));
			dirInfo->m_files[token] = archiveFilename;
		}

		it++;
	}
}

Bool ArchiveFileSystem::doesFileExist(const Char *filename) const
{
	if (isHDPortraitFile(filename)) {
		FileInfo info;
		return getHDPortraitFileInfo(filename, &info);
	}
	AsciiString path = filename;
	path.toLower();
	AsciiString token;

	const ArchivedDirectoryInfo *dirInfo = &m_rootDirectory;

	path.nextToken(&token, "\\/");

	while (!token.find('.') || path.find('.'))
	{
		ArchivedDirectoryInfoMap::const_iterator tempiter = dirInfo->m_directories.find(token);
		if (tempiter != dirInfo->m_directories.end()) 
		{
			dirInfo = &tempiter->second;
			path.nextToken(&token, "\\/");
		}
		else
		{
			// the directory doesn't exist, so return false
			return FALSE;
		}
	}

	// token is the filename, and dirInfo is the directory that this file is in.
	if (dirInfo->m_files.find(token) == dirInfo->m_files.end()) {
		return FALSE;
	}
	return TRUE;
}

File * ArchiveFileSystem::openFile(const Char *filename, Int access /* = 0 */)
{
	if (isHDPortraitFile(filename))
		return (access & (File::WRITE | File::CREATE)) ? NULL : openHDPortraitFile(filename);
	AsciiString archiveFilename;
	archiveFilename = getArchiveFilenameForFile(AsciiString(filename));

	if (archiveFilename.getLength() == 0) {
		return NULL;
	}

	return m_archiveFileMap[archiveFilename]->openFile(filename, access);
}

Bool ArchiveFileSystem::getFileInfo(const AsciiString& filename, FileInfo *fileInfo) const
{
	if (isHDPortraitFile(filename.str())) return getHDPortraitFileInfo(filename.str(), fileInfo);
	if (fileInfo == NULL) {
		return FALSE;
	}

	if (filename.getLength() <= 0) {
		return FALSE;
	}

	AsciiString archiveFilename = getArchiveFilenameForFile(filename);
	ArchiveFileMap::const_iterator it = m_archiveFileMap.find(archiveFilename);
	if (it != m_archiveFileMap.end())
	{
		return it->second->getFileInfo(filename, fileInfo);
	}
	else
	{
		return FALSE;
	}
}

// Where two archives hold the same file, loadIntoDirectoryTree keeps whichever was loaded first.
// That is the right rule for content, but Zero Hour ships downscaled copies of a number of the base
// game's textures in TexturesZH.big, and those win over the full-size originals in the base game's
// Textures.big purely because of load order.  For the named pair of archives, and only inside the
// named directory, keep whichever copy is actually the larger file.
void ArchiveFileSystem::prioritizeLargerFiles(const AsciiString& directory, const char *inferiorArchive, const char *superiorArchive)
{
	// walk down to the directory
	AsciiString path = directory;
	path.toLower();
	AsciiString token;

	ArchivedDirectoryInfo *dirInfo = &m_rootDirectory;
	while (path.nextToken(&token, "\\/"))
	{
		ArchivedDirectoryInfoMap::iterator dirIt = dirInfo->m_directories.find(token);
		if (dirIt == dirInfo->m_directories.end())
			return;

		dirInfo = &dirIt->second;
	}

	// find the archive that holds the bigger copies
	ArchiveFile *superior = NULL;
	AsciiString superiorName;
	for (ArchiveFileMap::iterator archiveIt = m_archiveFileMap.begin(); archiveIt != m_archiveFileMap.end(); ++archiveIt)
	{
		if (archiveIt->first.endsWithNoCase(superiorArchive))
		{
			superior = archiveIt->second;
			superiorName = archiveIt->first;
			break;
		}
	}

	if (superior == NULL)
		return;

	for (ArchivedFileLocationMap::iterator fileIt = dirInfo->m_files.begin(); fileIt != dirInfo->m_files.end(); ++fileIt)
	{
		if (!fileIt->second.endsWithNoCase(inferiorArchive))
			continue;

		ArchiveFileMap::iterator inferiorIt = m_archiveFileMap.find(fileIt->second);
		if (inferiorIt == m_archiveFileMap.end())
			continue;

		AsciiString filePath = directory;
		filePath.concat(fileIt->first);

		FileInfo inferiorInfo, superiorInfo;
		if (!inferiorIt->second->getFileInfo(filePath, &inferiorInfo))
			continue;
		if (!superior->getFileInfo(filePath, &superiorInfo))
			continue;

		if (superiorInfo.sizeLow > inferiorInfo.sizeLow)
		{
			DEBUG_LOG(("ArchiveFileSystem::prioritizeLargerFiles - %s (%d bytes) from %s wins over the %d byte copy in %s\n",
								 filePath.str(), superiorInfo.sizeLow, superiorName.str(), inferiorInfo.sizeLow, fileIt->second.str()));
			fileIt->second = superiorName;
		}
	}
}

AsciiString ArchiveFileSystem::getArchiveFilenameForFile(const AsciiString& filename) const
{
	AsciiString path;
	path = filename;
	path.toLower();
	AsciiString token;
	AsciiString debugpath;

	const ArchivedDirectoryInfo *dirInfo = &m_rootDirectory;

	path.nextToken(&token, "\\/");

	while (!token.find('.') || path.find('.')) {

		ArchivedDirectoryInfoMap::const_iterator it = dirInfo->m_directories.find(token);
		if (it != dirInfo->m_directories.end())
		{
			dirInfo = &it->second;
		}
		else
		{
			// the directory doesn't exist, so return NULL

			// dump the directories;
			//DEBUG_LOG(("directory %s not found in %s in archive file system\n", token.str(), debugpath.str()));
			//DEBUG_LOG(("directories in %s in archive file system are:\n", debugpath.str()));
			//ArchivedDirectoryInfoMap::const_iterator it = dirInfo->m_directories.begin();
			//while (it != dirInfo->m_directories.end()) {
			//	DEBUG_LOG(("\t%s\n", it->second.m_directoryName.str()));
			//	it++;
			//}
			//DEBUG_LOG(("end of directory list.\n"));
			return AsciiString::TheEmptyString;
		}

		debugpath.concat(token);
		debugpath.concat('\\');

		path.nextToken(&token, "\\/");
	}

	ArchivedFileLocationMap::const_iterator it = dirInfo->m_files.find(token);
	if (it != dirInfo->m_files.end())
	{
		return it->second;
	}
	else
	{
		return AsciiString::TheEmptyString;
	}

}

void ArchiveFileSystem::getFileListInDirectory(const AsciiString& currentDirectory, const AsciiString& originalDirectory, const AsciiString& searchName, FilenameList &filenameList, Bool searchSubdirectories) const
{
	ArchiveFileMap::const_iterator it = m_archiveFileMap.begin();
	while (it != m_archiveFileMap.end()) {
		if (isHDPortraitArchive(it->first)) { ++it; continue; }
		if (!isArchiveAllowed(it->first)) { ++it; continue; }
		if (!isForkArchive(it->first)) {
			it->second->getFileListInDirectory(currentDirectory, originalDirectory, searchName, filenameList, searchSubdirectories);
		} else {
			// The raw archive also lists members rejected at mount time. Enumerate only names
			// with a mounted provider, just as openFile/getFileInfo/doesFileExist do. A normal
			// archive may legitimately provide a name rejected from this art archive.
			FilenameList candidates;
			it->second->getFileListInDirectory(currentDirectory, originalDirectory, searchName, candidates, searchSubdirectories);
			for (FilenameListIter file = candidates.begin(); file != candidates.end(); ++file) {
				if (getArchiveFilenameForFile(*file).getLength() > 0)
					filenameList.insert(*file);
			}
		}
		it++;
	}
}

// The original menu shares texture names with Zero Hour. Give it private cache keys, then read
// precisely the owner's base archive; neither loose overlays nor HD packs can replace those bytes.
Bool ArchiveFileSystem::isOriginalMenuFile(const char *filename)
{
	if (!filename || !strstr(filename, "__")) return FALSE; // ordinary file reads allocate nothing here
	AsciiString lower(filename);
	lower.toLower();
	std::string path(lower.str());
	std::replace(path.begin(), path.end(), '\\', '/');
	const std::string marker("__generals_menu__");
	const size_t at = path.find(marker);
	if (at == std::string::npos || path.find("..") != std::string::npos) return FALSE;
	const std::string leaf = path.substr(at + marker.size());
	if (at == 0 && leaf.compare(0, strlen("data/ini/mappedimages/"), "data/ini/mappedimages/") == 0)
		return leaf.size() > 4 && leaf.substr(leaf.size() - 4) == ".ini";
	if (leaf.find('/') != std::string::npos || leaf.size() < 5 ||
		(leaf.substr(leaf.size() - 4) != ".tga" && leaf.substr(leaf.size() - 4) != ".dds")) return FALSE;
	if (at == 0 || path.substr(0, at) == "art/textures/") return TRUE;
	if (path.compare(0, 5, "data/") == 0)
	{
		const size_t slash = path.find('/', 5);
		if (slash != std::string::npos && FileSystem::isRetailLanguage(path.substr(5, slash-5).c_str()))
			return path.substr(slash+1, at-slash-1) == "art/textures/";
	}
	return FALSE;
}

namespace {
// Reads and metadata probes share the exact selected-install/fallback archive ordering.
template <typename Result, typename Probe>
Result baseGameMember(const ArchiveFileSystem &fs, const char *archiveName, Probe probe)
{
	AsciiString wanted = fs.m_baseGameDirectory;
	wanted.concat(archiveName);
	wanted.toLower();
	std::string expected(wanted.str());
	std::replace(expected.begin(), expected.end(), '\\', '/');
	// Prefer the installation the loader selected, then an already-mounted exact base basename.
	// The latter covers supported merged/split roots; WindowZH/INIZH/TexturesZH never match.
	for (Int pass = 0; pass < 2; ++pass)
		for (ArchiveFileMap::const_iterator it = fs.getArchiveFileMap().begin(); it != fs.getArchiveFileMap().end(); ++it)
		{
			AsciiString lower = it->first;
			lower.toLower();
			std::string path(lower.str());
			std::replace(path.begin(), path.end(), '\\', '/');
			const size_t slash = path.rfind('/');
			const std::string basename = path.substr(slash == std::string::npos ? 0 : slash + 1);
			if ((pass == 0 && path == expected) || (pass == 1 && strcasecmp(basename.c_str(), archiveName) == 0))
			{
				Result result = probe(*it->second);
				if (result) return result;
			}
		}
	return Result();
}
} // namespace

File *ArchiveFileSystem::openBaseGameFile(const AsciiString& filename, const char *archiveName)
{
	return baseGameMember<File *>(*this, archiveName, [&](ArchiveFile &archive) {
		return archive.openFile(filename.str(), File::READ | File::BINARY);
	});
}

Bool ArchiveFileSystem::baseGameFileExists(const AsciiString& filename, const char *archiveName) const
{
	return baseGameMember<Bool>(*this, archiveName, [&](ArchiveFile &archive) {
		FileInfo info;
		return archive.getFileInfo(filename, &info);
	});
}

File *ArchiveFileSystem::openOriginalMenuFile(const char *filename)
{
	if (!isOriginalMenuFile(filename)) return NULL;
	AsciiString lower(filename);
	lower.toLower();
	std::string path(lower.str());
	std::replace(path.begin(), path.end(), '\\', '/');
	const size_t marker = path.find("__generals_menu__");
	path.erase(marker, strlen("__generals_menu__"));
	const char *archive = path.compare(0, 9, "data/ini/") == 0 ? "INI.big" : "Textures.big";
	return openBaseGameFile(AsciiString(path.c_str()), archive);
}
