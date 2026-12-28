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
// Modified 2026 by İlyas Akın for the macOS/Linux port; see NOTICE.md and the git history.
// Modified 2025-2026 by Olcay Seygan for Zero Hour Reforged; see the git history.

/***********************************************************************************************
 ***              C O N F I D E N T I A L  ---  W E S T W O O D  S T U D I O S               ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : ww3d                                                         *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/ww3d2/dx8indexbuffer.h                       $*
 *                                                                                             *
 *              Original Author:: Greg Hjelstrom                                               *
 *                                                                                             *
 *                      $Author:: Jani_p                                                      $*
 *                                                                                             *
 *                     $Modtime:: 7/10/01 12:27p                                              $*
 *                                                                                             *
 *                    $Revision:: 12                                                          $*
 *                                                                                             *
 *---------------------------------------------------------------------------------------------*
 * Functions:                                                                                  *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

#if defined(_MSC_VER)
#pragma once
#endif

#ifndef DX8INDEXBUFFER_H
#define DX8INDEXBUFFER_H

#include "always.h"
#include "wwdebug.h"
#include "refcount.h"
#include "sphere.h"
#include "dx11twin.h"

class DX8Wrapper;
class SortingRendererClass;
struct IDirect3DIndexBuffer9;
class DX8IndexBufferClass;
class SortingIndexBufferClass;

// ----------------------------------------------------------------------------

class IndexBufferClass : public W3DMPO, public RefCountClass
{
	// nope, it's an ABC
	//W3DMPO_GLUE(IndexBufferClass)
protected:
	virtual ~IndexBufferClass();
public:
	IndexBufferClass(unsigned type, unsigned index_count, bool wide=false);

	void Copy(unsigned int* indices,unsigned start_index,unsigned index_count);
	void Copy(unsigned short* indices,unsigned start_index,unsigned index_count);

	// The number of entries and the width of a vertex reference are independent.
	// A dense mesh may use more than 65535 entries while still fitting 16-bit vertices.
	inline unsigned Get_Index_Count() const { return index_count; }
	inline bool Is_Wide() const { return wide; }
	inline unsigned Get_Index_Size() const { return wide ? sizeof(unsigned) : sizeof(unsigned short); }

	inline unsigned Type() const { return type; }

	void Add_Engine_Ref() const;
	void Release_Engine_Ref() const;
	inline unsigned Engine_Refs() const { return engine_refs; }

	class WriteLockClass
	{
		IndexBufferClass* index_buffer;
		void* indices;
#if !defined(ZH_RENDERER_SDL_GPU)
		DX11BufferLockClass dx11_lock;
#endif
	public:
		WriteLockClass(IndexBufferClass* index_buffer, int flags=0);
		~WriteLockClass();

		unsigned short* Get_Index_Array() { return index_buffer->Is_Wide() ? NULL : static_cast<unsigned short*>(indices); }
		unsigned* Get_Index_Array32() { return index_buffer->Is_Wide() ? static_cast<unsigned*>(indices) : NULL; }
	};

	class AppendLockClass
	{
		IndexBufferClass* index_buffer;
		void* indices;
#if !defined(ZH_RENDERER_SDL_GPU)
		DX11BufferLockClass dx11_lock;
#endif
	public:
		AppendLockClass(IndexBufferClass* index_buffer,unsigned start_index, unsigned index_range);
		~AppendLockClass();

		unsigned short* Get_Index_Array() { return index_buffer->Is_Wide() ? NULL : static_cast<unsigned short*>(indices); }
		unsigned* Get_Index_Array32() { return index_buffer->Is_Wide() ? static_cast<unsigned*>(indices) : NULL; }
	};

	static unsigned Get_Total_Buffer_Count();
	static unsigned Get_Total_Allocated_Indices();
	static unsigned Get_Total_Allocated_Memory();

protected:
	mutable int					engine_refs;
	unsigned						index_count;		// number of indices
	unsigned						type;
	bool							wide;
};


// HY 2/14/01
// Created
class DynamicIBAccessClass : public W3DMPO
{
	W3DMPO_GLUE(DynamicIBAccessClass)

	friend DX8Wrapper;
	friend SortingRendererClass;

	unsigned Type;
	unsigned short IndexCount;	
	unsigned short IndexBufferOffset;
	IndexBufferClass* IndexBuffer;

	void Allocate_Sorting_Dynamic_Buffer();
	void Allocate_DX8_Dynamic_Buffer();

public:
	DynamicIBAccessClass(unsigned short type, unsigned short index_count);
	~DynamicIBAccessClass();

	unsigned Get_Type() const { return Type; }
	unsigned short Get_Index_Count() const { return IndexCount; }

	// Call at the end of the execution, or at whatever time you wish to release
	// the recycled dynamic index buffer.
	static void _Deinit();
	static void _Reset(bool frame_changed);
	static unsigned short Get_Default_Index_Count(void);	///<current size of dynamic index buffer

	// To lock the index buffer, create instance of this write class locally.
	// The buffer is automatically unlocked when you exit the scope.
	class WriteLockClass
	{
		DynamicIBAccessClass* DynamicIBAccess;
		unsigned short* Indices;
#if !defined(ZH_RENDERER_SDL_GPU)
		DX11BufferLockClass DX11Lock;
#endif
	public:
		WriteLockClass(DynamicIBAccessClass* ib_access);
		~WriteLockClass();
		unsigned short* Get_Index_Array() { return Indices; }
	};

	friend WriteLockClass;
};


/**
** DX8IndexBufferClass
** This class wraps a DX8 index buffer.
*/
class DX8IndexBufferClass : public IndexBufferClass
{
	W3DMPO_GLUE(DX8IndexBufferClass)

	friend IndexBufferClass::WriteLockClass;
	friend IndexBufferClass::AppendLockClass;
public:
	enum UsageType {
		USAGE_DEFAULT=0,
		USAGE_DYNAMIC=1,
		USAGE_SOFTWAREPROCESSING=2,
		USAGE_NPATCHES=4
	};

	DX8IndexBufferClass(unsigned index_count,UsageType usage=USAGE_DEFAULT,bool wide=false);
	~DX8IndexBufferClass();

	inline IDirect3DIndexBuffer9* Get_DX8_Index_Buffer()	{ return index_buffer; }

	// Plain memory standing in for the D3D buffer when there is no render device.  Everything that
	// fills a buffer does so through the lock classes, and a run with no picture still fills them -
	// the terrain, the trees and the bridges all build theirs while the map loads, long before
	// anything would be drawn.  Writing into this instead keeps every one of those callers honest
	// and costs a heap block that nothing ever reads.
	unsigned short* Get_Scratch_Indices() { return Is_Wide() ? NULL : reinterpret_cast<unsigned short*>(scratch_indices); }
	unsigned* Get_Scratch_Indices32() { return Is_Wide() ? reinterpret_cast<unsigned*>(scratch_indices) : NULL; }

	// The Direct3D 11 copy of this buffer, or null on a run without -dx11.  A lock hands out the
	// twin's mirror instead of the D3D9 pointer; see dx11twin.h.
	inline DX11BufferTwinClass* Get_DX11_Twin()				{ return dx11_twin; }

private:
	IDirect3DIndexBuffer9*	index_buffer;		// actual dx8 index buffer
	unsigned char*			scratch_indices;	// used instead when there is no device
	DX11BufferTwinClass*	dx11_twin;			// the Direct3D 11 copy, null without -dx11
};



class SortingIndexBufferClass : public IndexBufferClass
{
	W3DMPO_GLUE(SortingIndexBufferClass)

	friend DX8Wrapper;
	friend SortingRendererClass;
	friend IndexBufferClass::WriteLockClass;
	friend IndexBufferClass::AppendLockClass;
	friend DynamicIBAccessClass::WriteLockClass;
public:
	SortingIndexBufferClass(unsigned index_count,bool wide=false);
	~SortingIndexBufferClass();

	const unsigned short* Get_Sorting_Index_Array() const { return Is_Wide() ? NULL : reinterpret_cast<const unsigned short*>(index_buffer); }
	const unsigned* Get_Sorting_Index_Array32() const { return Is_Wide() ? reinterpret_cast<const unsigned*>(index_buffer) : NULL; }

private:
	unsigned char* index_buffer;
};

extern int IndexBufferExceptionFunc(void);

#endif //DX8INDEXBUFFER_H

