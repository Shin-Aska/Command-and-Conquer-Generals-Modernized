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
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: Image.cpp ////////////////////////////////////////////////////////////////////////////////
// Created:   Colin Day, June 2001
// Desc:      High level representation of images, this is currently being
//						written so we have a way to refer to images in the windows
//						GUI, this system should be replaced with something that can
//						handle real image management or written to accomodate 
//						all parts of the engine that need images.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file int the GameEngine

#define DEFINE_IMAGE_STATUS_NAMES
#include "Lib/BaseType.h"
#include "Common/LocalFileSystem.h"
#include "Common/FileSystem.h"
#include "Common/Debug.h"
#include "Common/INI.h"
#include "Common/GlobalData.h"
#include "Common/OptionsCatalog.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/ModManager.h"
#include "Common/ModProfile.h"
#include "Common/Registry.h"
#include "Common/file.h"
#include "GameClient/Image.h"
#include "GameClient/OriginalMainMenu.h"
#include "Common/NameKeyGenerator.h"

static void parseRetiredField( INI *, void *, void *, const void * )
{
}

// PRIVATE DATA ///////////////////////////////////////////////////////////////////////////////////
const FieldParse Image::m_imageFieldParseTable[] =
{

	{ "Texture",				INI::parseAsciiString,							NULL, 		offsetof( Image, m_filename ) },
	{ "TextureWidth",		INI::parseInt,											NULL, 		offsetof( Image, m_textureSize.x ) },
	{ "TextureHeight",	INI::parseInt,											NULL, 		offsetof( Image, m_textureSize.y ) },
	{ "Coords",					Image::parseImageCoords,						NULL, 		offsetof( Image, m_UVCoords ) },
	{ "Status",					Image::parseImageStatus,						NULL, 		offsetof( Image, m_status ) },
	{ "DisplayHeight",	parseRetiredField,									NULL, 		0 },	// a stale rank insignia .ini on a player's disk still names it; an unknown field throws

	{ NULL,							NULL,																NULL, 		0 }

};

// PRIVATE FUNCTIONS //////////////////////////////////////////////////////////////////////////////
//-------------------------------------------------------------------------------------------------
/** Parse an image coordinates in the form of
	*
	* COORDS = Left:AAA Top:BBB Right:CCC Bottom:DDD */
//-------------------------------------------------------------------------------------------------
void Image::parseImageCoords( INI* ini, void *instance, void *store, const void* /*userData*/ )
{
	Int left = INI::scanInt(ini->getNextSubToken("Left"));
	Int top = INI::scanInt(ini->getNextSubToken("Top"));
	Int right = INI::scanInt(ini->getNextSubToken("Right"));
	Int bottom = INI::scanInt(ini->getNextSubToken("Bottom"));

	// get the image we're storing in
	Image *theImage = (Image *)instance;

	//
	// store the UV coords based on what we've read in and the texture size
	// defined for this image
	//
	Region2D uvCoords;

	uvCoords.lo.x = (Real)left;
	uvCoords.lo.y = (Real)top;
	uvCoords.hi.x = (Real)right;
	uvCoords.hi.y = (Real)bottom;
	
	// adjust the coords by texture size
	const ICoord2D *textureSize = theImage->getTextureSize();
	if( textureSize->x )
	{
		uvCoords.lo.x /= (Real)textureSize->x;
		uvCoords.hi.x /= (Real)textureSize->x;
	}  // end if
	if( textureSize->y )
	{
		uvCoords.lo.y /= (Real)textureSize->y;
		uvCoords.hi.y /= (Real)textureSize->y;
	}  // end if

	// store the uv coords
	theImage->setUV( &uvCoords );

	// compute the image size based on the coords we read and store
	ICoord2D imageSize;
	imageSize.x = right - left;
	imageSize.y = bottom - top;
	theImage->setImageSize( &imageSize );

}  // end parseImageCoord

//-------------------------------------------------------------------------------------------------
/** Parse the image status line */
//-------------------------------------------------------------------------------------------------
void Image::parseImageStatus( INI* ini, void *instance, void *store, const void* /*userData*/)
{	
	// use existing INI parsing for the bit strings
	INI::parseBitString32(ini, instance, store, imageStatusNames);

	//
	// if we are rotated 90 degrees clockwise we need to swap our width and height as
	// they were computed from the page location rect, which was for the rotated image
	// (see ImagePacker tool for more details)
	//
	UnsignedInt *theStatusBits = (UnsignedInt *)store;
	if( BitTest( *theStatusBits, IMAGE_STATUS_ROTATED_90_CLOCKWISE ) )
	{
		Image *theImage = (Image *)instance;
		ICoord2D imageSize;

		imageSize.x = theImage->getImageHeight();  // note it's height not width
		imageSize.y = theImage->getImageWidth();   // note it's width not height
		theImage->setImageSize( &imageSize );

	}  // end if

}  // end parseImageStatus

// PUBLIC DATA ////////////////////////////////////////////////////////////////////////////////////
ImageCollection *TheMappedImageCollection = NULL;  ///< mapped images

// PUBLIC FUNCTIONS////////////////////////////////////////////////////////////////////////////////
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
Image::Image( void )
{

	m_name.clear();
	m_filename.clear();
	m_textureSize.x = 0;
	m_textureSize.y = 0;
	m_UVCoords.lo.x = 0.0f;
	m_UVCoords.lo.y = 0.0f;
	m_UVCoords.hi.x = 1.0f;
	m_UVCoords.hi.y = 1.0f;
	m_imageSize.x = 0;
	m_imageSize.y = 0;
	m_rawTextureData = NULL;
	m_status = IMAGE_STATUS_NONE;

}  // end Image

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
Image::~Image( void )
{

}  // end ~Image

//-------------------------------------------------------------------------------------------------
/** Set a status bit into the existing status, return the previous status
	* bit collection from before the set */
//-------------------------------------------------------------------------------------------------
UnsignedInt Image::setStatus( UnsignedInt bit )
{
	UnsignedInt prevStatus = m_status;

	BitSet( m_status, bit );
	return prevStatus;

}  // end setStatus

//-------------------------------------------------------------------------------------------------
/** Clear a status bit from the existing status, return the previous
	* status bit collection from before the clear */
//-------------------------------------------------------------------------------------------------
UnsignedInt Image::clearStatus( UnsignedInt bit )
{
	UnsignedInt prevStatus = m_status;

	BitClear( m_status, bit );
	return prevStatus;

}  // end clearStatus

///////////////////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
ImageCollection::ImageCollection( void )
{
}  // end ImageCollection

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
ImageCollection::~ImageCollection( void )
{
  for (const auto &entry : m_hdPortraitImages)
    if (entry.second) entry.second->deleteInstance();
  for (std::map<unsigned,Image *>::iterator i=m_imageMap.begin();i!=m_imageMap.end();++i)
    i->second->deleteInstance();
}  // end ~ImageCollection

const Image *ImageCollection::resolveHDPortrait(const Image *original)
{
	if (!original || !TheGlobalData || !TheGlobalData->m_hdPortraits || !TheArchiveFileSystem ||
		!TheArchiveFileSystem->hasHDPortraitArchive() ||
		(original->getStatus() & IMAGE_STATUS_RAW_TEXTURE)) return original;
	if (ArchiveFileSystem::isHDPortraitFile(original->getFilename().str())) return original;
	const AsciiString name = original->getName();
	// Temporary caller-owned images never enter the collection's pointer cache.
	const auto owned = m_imageMap.find(TheNameKeyGenerator->nameToLowercaseKey(name));
	if (owned == m_imageMap.end() || owned->second != original) return original;
	const auto found = m_hdPortraitImages.find(original);
	if (found != m_hdPortraitImages.end()) return found->second ? found->second : original;
	m_hdPortraitImages[original] = NULL;
	if (name.isEmpty() || name.getLength() >= 128 || strstr(name.str(), "..")) return original;
	for (const unsigned char *p = (const unsigned char *)name.str(); *p; ++p)
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
			(*p >= '0' && *p <= '9') || *p == '_' || *p == '-' || *p == '.')) return original;
	AsciiString filename;
	filename.format("__modernized_portrait__%s.tga", name.str());
	Int width = 0, height = 0;
	if (!TheArchiveFileSystem->getHDPortraitDimensions(filename.str(), width, height)) return original;
	const ICoord2D *logical = original->getImageSize();
	const long long aspectDifference = (long long)width * logical->y - (long long)height * logical->x;
	const Int aspectTolerance = logical->x > logical->y ? logical->x : logical->y;
	if (width <= 0 || height <= 0 || width > 4096 || height > 4096 ||
		logical->x <= 0 || logical->y <= 0 || width <= logical->x || height <= logical->y ||
		aspectDifference > aspectTolerance || aspectDifference < -aspectTolerance) return original;
	Image *replacement = newInstance(Image);
	replacement->m_name = name;
	replacement->m_filename = filename;
	replacement->m_imageSize = *logical;
	replacement->m_textureSize.x = width;
	replacement->m_textureSize.y = height;
	replacement->m_UVCoords.lo.x = replacement->m_UVCoords.lo.y = 0.0f;
	replacement->m_UVCoords.hi.x = replacement->m_UVCoords.hi.y = 1.0f;
	// Standalone artwork is upright; the original rotation only described atlas storage.
	replacement->m_status = IMAGE_STATUS_NONE;
	m_hdPortraitImages[original] = replacement;
	return replacement;
}

void ImageCollection::invalidateHDPortrait(const Image *original)
{
	const auto cached = m_hdPortraitImages.find(original);
	if (cached == m_hdPortraitImages.end()) return;
	if (cached->second) cached->second->deleteInstance();
	m_hdPortraitImages.erase(cached);
}

//-------------------------------------------------------------------------------------------------
/** adds the given image to the collection, transfers ownership to this object */
//-------------------------------------------------------------------------------------------------
void ImageCollection::addImage( Image *image )
{
  const auto previous = m_imageMap.find(TheNameKeyGenerator->nameToLowercaseKey(image->getName()));
  if (previous != m_imageMap.end()) invalidateHDPortrait(previous->second);
  m_imageMap[TheNameKeyGenerator->nameToLowercaseKey(image->getName())]=image;
}  // end newImage

//-------------------------------------------------------------------------------------------------
/** Find an image given the image name */
//-------------------------------------------------------------------------------------------------
const Image *ImageCollection::findImageByName( const AsciiString& name )
{
  std::map<unsigned,Image *>::iterator i=m_imageMap.find(TheNameKeyGenerator->nameToLowercaseKey(name));
  if (i!=m_imageMap.end())
    return i->second;
  return NULL;
}  // end findImageByName

//-------------------------------------------------------------------------------------------------
/** Load this image collection with all the images specified in the INI files
	* for the proper texture size directory */
//-------------------------------------------------------------------------------------------------
void ImageCollection::load( Int textureSize )
{
	char buffer[ _MAX_PATH ];
	INI ini;
	// first load in the user created mapped image files if we have them.
	AsciiString userDataPath;	
	if(TheGlobalData)
	{
		// "is there a *.ini?" - asked of the file system, which also closes what it opens (C1; the
		// FindFirstFile this was left its handle open, defect 11)
		std::vector<AsciiString> userImageFiles;
		userDataPath.format("%sINI\\MappedImages",TheGlobalData->getPath_UserData().str());
		TheLocalFileSystem->getFilesInDirectory(userDataPath, AsciiString("*.ini"), userImageFiles);
		if(!userImageFiles.empty())
		{
			ini.loadDirectory(userDataPath, TRUE, INI_LOAD_OVERWRITE, NULL );
		}
	}

	// construct path to the mapped images folder of the correct texture size
	sprintf( buffer, "Data\\INI\\MappedImages\\TextureSize_%d", textureSize );

	// load all the ine files in that directory

	ini.loadDirectory( AsciiString( buffer ), TRUE, INI_LOAD_OVERWRITE, NULL );

	ini.loadDirectory("Data\\INI\\MappedImages\\HandCreated", TRUE, INI_LOAD_OVERWRITE, NULL );

	// Keep these extra mappings out of mod profiles, including mods that
	// reuse the retail names and sizes for their own artwork.
	const char *hud = "Data\\INI\\ClassicFactionHud.ini";
	if (!Mods::active() && TheFileSystem && TheFileSystem->doesFileExist(hud))
	{
		ini.load(hud, INI_LOAD_OVERWRITE, NULL);
		bindClassicHudArtwork();
	}

}  // end load

// The control bar holds the original image pointers across layout changes.
// Choose the art at draw time so switching to Unified restores every shared
// detail (including the power meter) without rebuilding the image collection.
const Image *Image::withClassicHudArtwork() const
{
	if (m_classicHudArtwork && TheGlobalData && TheGlobalData->m_hudLayout == HUD_LAYOUT_RETAIL &&
		TheGlobalData->m_hudPlacement != HUD_PLACEMENT_UNIFIED)
		return m_classicHudArtwork;
	return this;
}

const Image *ImageCollection::resolveForDisplay(const Image *original)
{
	if (!original) return NULL;
	const Image *hud = original->withClassicHudArtwork();
	return hud != original ? hud : resolveHDPortrait(original);
}

void ImageCollection::bindClassicHudArtwork()
{
	if (Mods::active() || !TheFileSystem) return;
	static const char prefix[] = "Classic4x_";
	for (const auto &entry : m_imageMap)
	{
		Image &art = *entry.second;
		if (!art.m_name.startsWithNoCase(prefix)) continue;
		const auto found = m_imageMap.find(TheNameKeyGenerator->nameToLowercaseKey(art.m_name.str() + sizeof(prefix) - 1));
		if (found == m_imageMap.end()) continue;

		Image &original = *found->second;
		if (original.m_status != IMAGE_STATUS_NONE || art.m_status != IMAGE_STATUS_NONE ||
			original.m_rawTextureData || original.m_imageSize.x <= 0 || original.m_imageSize.y <= 0 ||
			art.m_imageSize.x != 4LL * original.m_imageSize.x || art.m_imageSize.y != 4LL * original.m_imageSize.y)
			continue;
		AsciiString path("Art\\Textures\\");
		path.concat(art.m_filename);
		if (!TheFileSystem->doesFileExist(path.str())) continue;

		// Only the texture and UV region are larger. Hit boxes, split seams
		// and animation distances stay in the original design coordinates.
		art.m_imageSize = original.m_imageSize;
		original.m_classicHudArtwork = &art;
	}
}

const Image *ImageCollection::findOriginalMenuImage(const AsciiString& name)
{
	// Keep the selected layout and its private retail art for everything
	// except the menu images that the active mod actually replaces.
	if (Mods::active() && OriginalMainMenu::skinImage(name.str()))
	{
		const Image *image = findImageByName(name);
		if (image && Mods::current().hasTexture(image->getFilename().str(), GetRegistryLanguage().str()))
			return image;
	}
	AsciiString original("OriginalGeneralsMenu_");
	original.concat(name);
	const Image *image = findImageByName(original);
	return image;
}

Bool ImageCollection::loadOriginalMenuImages()
{
	if (m_originalMenuImagesTried) return m_originalMenuImagesLoaded;
	if (!TheArchiveFileSystem || TheArchiveFileSystem->getArchiveFileMap().empty()) return FALSE;
	m_originalMenuImagesTried = TRUE; // negative availability is cached for this collection's lifetime
	File *layout = TheArchiveFileSystem->openBaseGameFile("Window\\Menus\\MainMenu.wnd", "Window.big");
	if (!layout) return FALSE;
	std::string retail;
	char bytes[4096];
	Int count;
	while ((count = layout->read(bytes, sizeof(bytes))) > 0) retail.append(bytes, count);
	layout->close();
	if (OriginalMainMenu::assemble(retail).empty()) return FALSE;
	// These atlases contain the menu skin, logo, backdrop and faction panels. Missing base art
	// selects the complete Zero Hour fallback, never an original layout with invisible controls.
	static const char *const textures[] = {
		"MainMenuBackdropuserinterface.tga", "SCSmShellUserInterface512_001.tga", "SCLogosUserInterface512_001.tga"
	};
	for (Int i = 0; i < 13; ++i)
	{
		AsciiString path;
		if (i < 3) path.format("Art\\Textures\\%s", textures[i]);
		else path.format("Art\\Textures\\SCShellUserInterface512_%03d.tga", i - 2);
		if (!TheArchiveFileSystem->baseGameFileExists(path, "Textures.big")) return FALSE;
	}
	// These standalone retail textures are the ruler and the score backdrops. They share
	// the menu skin but cannot borrow the expansion's blue copies when Original is active.
	static const char *const backdrops[] = { "MainMenuRuleruserinterface.tga", "MutiPlayer_ScoreScreenuserinterface.tga",
		"America_ScoreScreenuserinterface.tga", "China_ScoreScreenuserinterface.tga", "GLA_ScoreScreenuserinterface.tga" };
	for (Int i = 0; i < (Int)ARRAY_SIZE(backdrops); ++i)
	{
		AsciiString path("Art\\Textures\\");
		path.concat(backdrops[i]);
		if (!TheArchiveFileSystem->baseGameFileExists(path, "Textures.big")) return FALSE;
	}
	static const char *const files[] = {
		"Data\\INI\\MappedImages\\TextureSize_512\\HandCreatedMappedImages.INI",
		"Data\\INI\\MappedImages\\HandCreated\\HandCreatedMappedImages.INI",
		"Data\\INI\\MappedImages\\TextureSize_512\\SCLogosUserInterface512.INI",
		"Data\\INI\\MappedImages\\TextureSize_512\\SCShellUserInterface512.INI",
		"Data\\INI\\MappedImages\\TextureSize_512\\SCSmShellUserInterface512.INI"
	};
	// Check every source before parsing: a partial installation falls back to Zero Hour.
	for (Int i = 0; i < (Int)ARRAY_SIZE(files); ++i)
	{
		if (!TheArchiveFileSystem->baseGameFileExists(files[i], "INI.big")) return FALSE;
	}
	ImageCollection originals;
	ImageCollection *normal = TheMappedImageCollection;
	TheMappedImageCollection = &originals;
	try
	{
		INI ini;
		for (Int i = 0; i < (Int)ARRAY_SIZE(files); ++i)
		{
			AsciiString path("__generals_menu__");
			path.concat(files[i]);
			ini.load(path, INI_LOAD_OVERWRITE, NULL);
		}
	}
	catch (...)
	{
		TheMappedImageCollection = normal;
		throw;
	}
	TheMappedImageCollection = normal;
	static const char *const requiredImages[] = { "BlackSquare", "GeneralsLogo", "MainMenuRuler", "MainMenuBackdrop", "MutiPlayer_ScoreScreen",
		"America_ScoreScreen", "China_ScoreScreen", "GLA_ScoreScreen", "Buttons-Left", "Buttons-Pushed-Left",
		"Buttons-HiLite-Left", "Buttons-Disabled-Left" };
	for (Int i = 0; i < (Int)ARRAY_SIZE(requiredImages); ++i)
		if (!originals.findImageByName(requiredImages[i])) return FALSE;
	std::map<std::string, Bool> texturesPresent;
	for (auto it = originals.m_imageMap.begin(); it != originals.m_imageMap.end();)
	{
		const auto current = it++;
		Image *image = current->second;
		AsciiString name("OriginalGeneralsMenu_");
		name.concat(image->getName());
		// An explicitly mapped Original skin image (such as the title) owns this name.
		if (findImageByName(name))
			continue;
		// The retail INIs also contain obsolete definitions whose textures never shipped
		// (MainMenuBlackBorder among them). Do not namespace a missing texture into a live menu.
		const std::string filename(image->getFilename().str());
		std::map<std::string, Bool>::iterator present = texturesPresent.find(filename);
		if (present == texturesPresent.end())
		{
			AsciiString path("Art\\Textures\\");
			path.concat(image->getFilename());
			const Bool exists = TheArchiveFileSystem->baseGameFileExists(path, "Textures.big");
			present = texturesPresent.insert(std::make_pair(filename, exists)).first;
		}
		if (!present->second)
			continue;
		image->setName(name);
		AsciiString texture("__generals_menu__");
		texture.concat(image->getFilename());
		image->setFilename(texture);
		addImage(image);
		originals.m_imageMap.erase(current); // ownership transferred; unused images stay with originals
	}
	m_originalMenuImagesLoaded = TRUE;
	return TRUE;
}

const Image *FindOriginalGeneralsMenuImage(const AsciiString& name)
{
	return TheMappedImageCollection && TheMappedImageCollection->loadOriginalMenuImages()
		? TheMappedImageCollection->findOriginalMenuImage(name) : NULL;
}

// The image collection caches both the usable layout and its private artwork together.
bool OriginalMainMenuAvailable()
{
	return TheMappedImageCollection && TheMappedImageCollection->loadOriginalMenuImages();
}
