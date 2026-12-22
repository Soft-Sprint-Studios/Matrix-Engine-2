/*
===============================================
Pathos Engine - Created by Andrew Stephen "Overfloater" Lucas

Copyright 2016
All Rights Reserved.
===============================================
*/

#include <SDL3/SDL.h>

#include "includes.h"
#include "file.h"
#include "system.h"
#include "enginestate.h"
#include "file_interface.h"

// Declaration of object
CFileCache gFileCache;

struct fl_case_match_t
{
	const Char* target;
	CString matched;
	bool found;
};

//=============================================
// @brief Matches a directory entry name case-insensitively
//
//=============================================
static SDL_EnumerationResult SDLCALL FL_MatchCaseCallback( void* userdata, const Char* dirname, const Char* fname )
{
	fl_case_match_t* pdata = static_cast<fl_case_match_t*>(userdata);
	if(!qstrcicmp(fname, pdata->target))
	{
		pdata->matched = fname;
		pdata->found = true;
		return SDL_ENUM_SUCCESS;
	}
	return SDL_ENUM_CONTINUE;
}

//=============================================
// @brief Resolves a file path case-insensitively and normalizes slashes
//
//=============================================
static bool FL_ResolvePath( const Char* pstrpath, CString& outResolved )
{
	if(!pstrpath || !qstrlen(pstrpath))
		return false;

	CString normalized;
	for(const Char* p = pstrpath; *p; p++)
		normalized << ((*p == '\\' || *p == '/') ? PATH_SLASH_CHAR : *p);

	SDL_PathInfo info;
	if(SDL_GetPathInfo(normalized.c_str(), &info))
	{
		outResolved = normalized;
		return true;
	}

	const Char* pstr = normalized.c_str();
	CString current;
	bool hasPrefixSlash = false;

	if(*pstr == PATH_SLASH_CHAR)
	{
		current << PATH_SLASH_CHAR;
		hasPrefixSlash = true;
		while(*pstr == PATH_SLASH_CHAR)
			pstr++;
	}
	else if(pstr[0] && pstr[1] == ':')
	{
		current << pstr[0] << pstr[1];
		pstr += 2;
		if(*pstr == PATH_SLASH_CHAR)
		{
			current << PATH_SLASH_CHAR;
			hasPrefixSlash = true;
			while(*pstr == PATH_SLASH_CHAR)
				pstr++;
		}
	}

	while(*pstr)
	{
		const Char* pbegin = pstr;
		while(*pstr && *pstr != PATH_SLASH_CHAR)
			pstr++;

		CString segment(pbegin, static_cast<Uint32>(pstr - pbegin));
		while(*pstr == PATH_SLASH_CHAR)
			pstr++;

		if(segment.empty())
			continue;

		CString nextPath;
		if(!current.empty())
		{
			nextPath << current;
			if(!hasPrefixSlash)
				nextPath << PATH_SLASH_CHAR;
		}
		nextPath << segment;
		hasPrefixSlash = false;

		if(!qstrcmp(segment.c_str(), ".") || !qstrcmp(segment.c_str(), "..") || SDL_GetPathInfo(nextPath.c_str(), &info))
		{
			current = nextPath;
			continue;
		}

		const Char* pdir = current.empty() ? "." : current.c_str();
		fl_case_match_t match;
		match.target = segment.c_str();
		match.found = false;

		SDL_EnumerateDirectory(pdir, FL_MatchCaseCallback, &match);
		if(!match.found)
			return false;

		if(!current.empty() && current.c_str()[current.length() - 1] != PATH_SLASH_CHAR)
			current << PATH_SLASH_CHAR;
		current << match.matched;
	}

	outResolved = current;
	return !outResolved.empty();
}

//=============================================
// @brief Constructor
//
//=============================================
CFileCache::CFileCache( void )
{
}

//=============================================
// @brief Destructor
//
//=============================================
CFileCache::~CFileCache( void )
{
	if(m_fileCacheMap.empty())
		return;

	FileCacheMap_t::iterator it = m_fileCacheMap.begin();
	while(it != m_fileCacheMap.end())
	{
		delete it->second;
		it++;
	}
}

//=============================================
// @brief Loads a file into memory
//
//=============================================
const byte* CFileCache::LoadFile( const Char* pstrpath, Uint32* psize )
{
	FileCacheMap_t::iterator it = m_fileCacheMap.find(pstrpath);
	if(it != m_fileCacheMap.end())
	{
		it->second->refcount++;
		return it->second->pfile;
	}
	else
	{
		SDL_IOStream* pf = SDL_IOFromFile(pstrpath, "rb");
		if(!pf)
		{
			CString resolved;
			if(FL_ResolvePath(pstrpath, resolved))
				pf = SDL_IOFromFile(resolved.c_str(), "rb");
		}
		if(!pf)
		{
			SDL_ClearError();
			return nullptr;
		}

		SDL_SeekIO(pf, 0, SDL_IO_SEEK_END);
		Int32 size = static_cast<Int32>(SDL_TellIO(pf));
		SDL_SeekIO(pf, 0, SDL_IO_SEEK_SET);

		byte* pbuffer = new byte[size+1];
		size_t numbytes = SDL_ReadIO(pf, pbuffer, size);
		SDL_CloseIO(pf);

		if(numbytes != size)
		{
			delete[] pbuffer;
			pbuffer =  nullptr;
			return nullptr;
		}

		// null terminate all files
		pbuffer[size] = '\0';

		file_t* pnew = new file_t;
		pnew->pfile = pbuffer;
		pnew->filesize = size;
		pnew->refcount = 1;

		if(psize)
			*psize = size;

		it = m_fileCacheMap.insert(std::pair<CString, file_t*>(pstrpath, pnew)).first;
		std::pair<FilePtrCacheIteratorMap_t::iterator, bool> result = m_filePtrCacheIteratorMap.insert(std::pair<const byte*, FileCacheMap_t::iterator>(pnew->pfile, it));
		if(!result.second)
			Con_EPrintf("%s - Iterator for '%s' already inside file pointer->cache iterator map.\n", __FUNCTION__, pstrpath);

		return pnew->pfile;
	}
}

//=============================================
// @brief Reduces refcount on a file, and removes 
// it is refcount is zero
//
//=============================================
bool CFileCache::FreeFile( const void* pfile )
{
	const byte* pfileptr = reinterpret_cast<const byte*>(pfile);
	FilePtrCacheIteratorMap_t::iterator it = m_filePtrCacheIteratorMap.find(pfileptr);
	if(it == m_filePtrCacheIteratorMap.end())
	{
		Con_Printf("%s - A file pointer was not found inside the cache.\n", __FUNCTION__);
		return false;
	}

	// Safeguard against error
	FileCacheMap_t::iterator itCache = it->second;
	if(itCache->second->refcount > 0)
		itCache->second->refcount--;

	if(itCache->second->refcount <= 0)
	{
		delete itCache->second;
		m_fileCacheMap.erase(itCache);
		m_filePtrCacheIteratorMap.erase(it);
		return true;
	}
	else
	{
		return false;
	}
}

//=============================================
// @brief Dumps open files list
//
//=============================================
void CFileCache::Dump( void )
{
	if(m_fileCacheMap.empty())
	{
		Con_Printf("File cache is empty.\n");
		return;
	}

	Con_Printf("Number of files loaded: %d.\n", m_fileCacheMap.size());

	Uint32 index = 0;
	FileCacheMap_t::iterator it = m_fileCacheMap.begin();
	while(it != m_fileCacheMap.end())
	{
		file_t* pfile = it->second;
		Float sizemb = static_cast<Float>(pfile->filesize) / 1024.0f * 1024.0f;

		Con_Printf("\t%d - File '%s', size: %.2f mb, reference count: %d.\n", index, it->first.c_str(), sizemb, pfile->refcount);
		index++;
		it++;
	}
}

//
// Engine file functions
//
file_interface_t ENGINE_FILE_FUNCTIONS =
{
	FL_LoadFile,			//pfnLoadFile
	FL_WriteFile,			//pfnWriteFile
	FL_WriteLogFile,		//pfnWriteLogFile
	FL_FreeFile,			//pfnFreeFile
	FL_FileExists,			//pfnFileExists
	FL_DeleteFile,			//pfnDeleteFile
	FL_CreateDirectory,		//pfnCreateDirectory
	FL_GetFileDate,			//pfnGetFileDate
	FL_CompareFileDates,	//pfnCompareFileDates
	FL_GetGameDirectory,	//pfnGetGameDirectory
};

//=============================================
// @brief Writes data to a specified file
//
// @param pdata Pointer to data block to be written
// @param size Size of data to be written
// @param pstrpath Path to write the file to
// @param append If true, the data will be appeneded to a file with this name if it already exists
// @return TRUE if write was successful, FALSE otherwise
//=============================================
bool FL_WriteFile( const byte* pdata, Uint32 size, const Char* pstrpath, bool append )
{
	CString filepath;
	filepath << ens.gamedir << PATH_SLASH_CHAR << pstrpath;

	if(ens.pfileiologfile)
	{
		CString str;
		str << "Opening file " << pstrpath << " for writing";

		if(append)
			str << " to append";

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	SDL_IOStream* pf = SDL_IOFromFile(filepath.c_str(), append ? "ab" : "wb");
	if(!pf)
	{
		Con_EPrintf("Failed to open %s for writing: %s.\n", filepath.c_str(), SDL_GetError());
		SDL_ClearError();
		return false;
	}

	size_t numbytes = SDL_WriteIO(pf, pdata, size);
	SDL_CloseIO(pf);

	if(!append)
		Con_DPrintf("Wrote %d bytes for %s.\n", numbytes, pstrpath);

	return (numbytes == size) ? true : false;
}

//=============================================
// @brief Writes data to a specified log file
//
// @param pdata Pointer to data block to be written
// @param size Size of data to be written
// @param pstrpath Path to write the file to
// @param append If true, the data will be appeneded to a file with this name if it already exists
// @return TRUE if write was successful, FALSE otherwise
//=============================================
bool FL_WriteLogFile( const byte* pdata, Uint32 size, const Char* pstrpath, bool append )
{
	CString filepath;
	filepath << ens.gamedir << PATH_SLASH_CHAR << pstrpath;

	SDL_IOStream* pf = SDL_IOFromFile(filepath.c_str(), append ? "ab" : "wb");
	if(!pf)
	{
		SDL_ClearError();
		return false;
	}

	size_t numbytes = SDL_WriteIO(pf, pdata, size);
	SDL_CloseIO(pf);

	return (numbytes == size) ? true : false;
}

//=============================================
// @brief Writes data to a specified file starting from the root folder
//
// @param pdata Pointer to data block to be written
// @param size Size of data to be written
// @param pstrpath Path to write the file to
// @param append If true, the data will be appeneded to a file with this name if it already exists
// @return TRUE if write was successful, FALSE otherwise
//=============================================
bool FL_WriteFileRoot( const byte* pdata, Uint32 size, const Char* pstrpath, bool append )
{
	if(ens.pfileiologfile)
	{
		CString str;
		str << "Opening file " << pstrpath << " for writing";
		if(append)
			str << " to append";

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	SDL_IOStream* pf = SDL_IOFromFile(pstrpath, append ? "ab" : "wb");
	if(!pf)
	{
		Con_EPrintf("Failed to open %s for writing: %s.\n", pstrpath, SDL_GetError());
		SDL_ClearError();
		return false;
	}

	size_t numbytes = SDL_WriteIO(pf, pdata, size);
	SDL_CloseIO(pf);

	if(!append)
		Con_DPrintf("Wrote %d bytes for %s.\n", numbytes, pstrpath);
	return (numbytes == size) ? true : false;
}

//=============================================
// @brief Loads in data from a file
//
// @param pstrpath Path to file to load
// @param psize Pointer to Uint32 to store the size of the file
// @return Pointer to file data if successfully loaded, nullptr otherwise
//=============================================
const byte* FL_LoadFile( const Char* pstrpath, Uint32* psize )
{
	CString filepath;
	filepath << ens.gamedir << PATH_SLASH_CHAR << pstrpath;

	Double timeBegin = 0;
	if(ens.pfileiologfile)
	{
		timeBegin = Sys_FloatTime();

		CString str;
		str << "Opening file " << pstrpath << " for reading";

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	Uint32 filesize = 0;
	const byte* pfile = gFileCache.LoadFile(filepath.c_str(), &filesize);
	if(!pfile && qstrcmp(ens.gamedir, COMMON_GAMEDIR))
	{
		// Try loading from the base dir if it's a mod
		filepath.clear();
		filepath << COMMON_GAMEDIR << PATH_SLASH_CHAR << pstrpath;

		pfile = gFileCache.LoadFile(filepath.c_str(), &filesize);
	}

	if(!pfile)
	{
		SDL_ClearError();
		return nullptr;
	}

	if(ens.pfileiologfile)
	{
		Double timeEnd = Sys_FloatTime();
		Double duration = timeEnd - timeBegin;

		CString str;
		str << "Read file in " << static_cast<Float>(duration) << " seconds, " << filesize << " bytes." << NEWLINE;
		ens.pfileiologfile->Write(str.c_str());
	}

	if(psize)
		(*psize) = filesize;

	return pfile;
}

//=============================================
// @brief Loads in data from a file starting from the root folder
//
// @param pstrpath Path to file to load
// @param psize Pointer to Uint32 to store the size of the file
// @return Pointer to file data if successfully loaded, nullptr otherwis
//=============================================
const byte* FL_LoadFileFromRoot( const Char* pstrpath, Uint32* psize )
{
	Double timeBegin = 0;
	if(ens.pfileiologfile)
	{
		timeBegin = Sys_FloatTime();

		CString str;
		str << "Opening file " << pstrpath << " for reading";

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}
	
	Uint32 filesize = 0;
	const byte* pfile = gFileCache.LoadFile(pstrpath, &filesize);
	if(!pfile)
	{
		SDL_ClearError();
		return nullptr;
	}

	if(ens.pfileiologfile)
	{
		Double timeEnd = Sys_FloatTime();
		Double duration = timeEnd - timeBegin;

		CString str;
		str << "Read file in " << static_cast<Float>(duration) << " seconds, " << filesize << " bytes." << NEWLINE;
		ens.pfileiologfile->Write(str.c_str());
	}

	if(psize)
		(*psize) = filesize;

	return pfile;
}

//=============================================
// @brief Frees memory allocated for a file that was loaded
//
// @param pf Pointer to file data in memory
//=============================================
void FL_FreeFile( const void* pfile )
{
	gFileCache.FreeFile(pfile);
}

//=============================================
// @brief Checks if a file exists at the given path
//
// @param pstrpath File path to check
// @return TRUE if file exists, FALSE otherwise
//=============================================
bool FL_FileExists( const Char* pstrpath )
{
	if(ens.pfileiologfile)
	{
		CString str;
		str << "Opening file " << pstrpath << " to check if it exists";

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	CString filepath;
	filepath << ens.gamedir << PATH_SLASH_CHAR << pstrpath;

	SDL_IOStream* pf = SDL_IOFromFile(filepath.c_str(), "rb");
	if(!pf)
	{
		CString resolved;
		if(FL_ResolvePath(filepath.c_str(), resolved))
			pf = SDL_IOFromFile(resolved.c_str(), "rb");
	}
	if(!pf && qstrcmp(ens.gamedir, COMMON_GAMEDIR))
	{
		// Try loading from the base dir if it's a mod
		filepath.clear();
		filepath << COMMON_GAMEDIR << PATH_SLASH_CHAR << pstrpath;

		pf = SDL_IOFromFile(filepath.c_str(), "rb");
		if(!pf)
		{
			CString resolved;
			if(FL_ResolvePath(filepath.c_str(), resolved))
				pf = SDL_IOFromFile(resolved.c_str(), "rb");
		}
	}

	if(!pf)
		return false;

	SDL_CloseIO(pf);
	return true;
}

//=============================================
// @brief Deletes a directory path starting from the mod folder
//
// @return TRUE if successful, FALSE otherwise
//=============================================
bool FL_DeleteFile( const Char* pstrpath )
{
	if(ens.pfileiologfile)
	{
		CString str;
		str << "Deleting file " << pstrpath;

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	if(!pstrpath || !qstrlen(pstrpath))
		return false;

	CString filepath;
	filepath << ens.gamedir << PATH_SLASH_CHAR << pstrpath;

	if(remove(filepath.c_str()))
	{
		Con_EPrintf("%s - Could not delete '%s'.\n", filepath.c_str());
		return false;
	}

	return true;
}

//=============================================
// @brief Deletes a directory path starting from the root folder
//
// @return TRUE if successful, FALSE otherwise
//=============================================
bool FL_DeleteFileRoot( const Char* pstrpath )
{
	if(ens.pfileiologfile)
	{
		CString str;
		str << "Deleting file " << pstrpath;

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	if(remove(pstrpath))
	{
		Con_EPrintf("%s - Could not delete '%s'.\n", pstrpath);
		return false;
	}

	return true;
}

//=============================================
// @brief Creates a directory path recursively
//
// @param pstrpath The directory path to create
// @return TRUE if successful, FALSE otherwise
//=============================================
bool FL_CreateDirectory( const Char* pstrpath )
{
	if(ens.pfileiologfile)
	{
		CString str;
		str << "Creating directory " << pstrpath;

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	CString filepath;
	filepath << ens.gamedir << PATH_SLASH_CHAR << pstrpath;

	SDL_PathInfo info;
	bool pathExists = SDL_GetPathInfo(filepath.c_str(), &info);

	if(!pathExists)
	{
		CString createpath;

		// Process it per slash
		const Char* pstr = filepath.c_str();
		const Char* pstrnextbegin = pstr;
		while(*pstr)
		{
			pstr++;

			if((*pstr) == PATH_SLASH_CHAR || (*pstr) == '\\' || (*pstr) == '\0')
			{
				Uint32 length = (pstr - pstrnextbegin);
				CString foldername(pstrnextbegin, length);

				createpath << foldername << PATH_SLASH_CHAR;
				
				SDL_PathInfo subinfo;
				if(!SDL_GetPathInfo(createpath.c_str(), &subinfo))
				{
					if(!SDL_CreateDirectory(createpath.c_str()))
						return false;
				}
				else if(subinfo.type != SDL_PATHTYPE_DIRECTORY)
				{
					return false;
				}

				while((*pstr) && ((*pstr) == PATH_SLASH_CHAR || (*pstr) == '\\'))
					pstr++;

				pstrnextbegin = pstr;
			}
		}

		return true;
	}
	else
	{
		// Check if it's a directory
		if(info.type == SDL_PATHTYPE_DIRECTORY)
			return true;
		else
			return false;
	}
}


//=============================================
// @brief Compares file dates
//
// @param d1 File 1 date info reference
// @param d1 File 2 date info reference
// @return Result of comparison
//=============================================
Int32 FL_CompareFileDates( const file_dateinfo_t& d1, const file_dateinfo_t& d2 )
{
	if(d1.year == d2.year
		&& d1.month == d2.month
		&& d1.day == d2.day
		&& d1.hour == d2.hour
		&& d1.minute == d2.minute
		&& d1.second == d2.second)
		return 0;

	if(d1.year < d2.year)
		return 1;

	if(d1.year == d2.year 
		&& d1.month < d2.month)
		return 1;

	if(d1.year == d2.year
		&& d1.month == d2.month
		&& d1.day < d2.day)
		return 1;

	if(d1.year == d2.year
		&& d1.month == d2.month
		&& d1.day == d2.day
		&& d1.hour < d2.hour)
		return 1;

	if(d1.year == d2.year
		&& d1.month == d2.month
		&& d1.day == d2.day
		&& d1.hour == d2.hour
		&& d1.minute < d2.minute)
		return 1;

	if(d1.year == d2.year
		&& d1.month == d2.month
		&& d1.day == d2.day
		&& d1.hour == d2.hour
		&& d1.minute == d2.minute
		&& d1.second < d2.second)
		return 1;

	return -1;
}

//=============================================
// @brief Return the modification date of a file
//
//=============================================
bool FL_GetFileDate( const Char* pstrFile, file_dateinfo_t& dateinfo )
{
	CString filepath;
	filepath << ens.gamedir << PATH_SLASH_CHAR << pstrFile;

	if(ens.pfileiologfile)
	{
		CString str;
		str << "Opening file " << filepath << " to get file date";

		if(ens.gamestate == GAME_RUNNING)
			str << "[GAME ACTIVE]";
		else if(ens.gamestate == GAME_LOADING)
			str << "[GAME LOADING]";
		else
			str << "[GAME INACTIVE]";

		str << "." << NEWLINE;

		ens.pfileiologfile->Write(str.c_str());
	}

	SDL_PathInfo info;
	bool success = SDL_GetPathInfo(filepath.c_str(), &info);
	if(!success)
	{
		CString resolved;
		if(FL_ResolvePath(filepath.c_str(), resolved))
			success = SDL_GetPathInfo(resolved.c_str(), &info);
	}
	if(!success && qstrcmp(ens.gamedir, COMMON_GAMEDIR))
	{
		// Try loading from the base dir if it's a mod
		filepath.clear();
		filepath << COMMON_GAMEDIR << PATH_SLASH_CHAR << pstrFile;

		success = SDL_GetPathInfo(filepath.c_str(), &info);
		if(!success)
		{
			CString resolved;
			if(FL_ResolvePath(filepath.c_str(), resolved))
				success = SDL_GetPathInfo(resolved.c_str(), &info);
		}
	}

	if(!success)
	{
		Con_DPrintf("%s - Failed to open '%s' for reading.\n", __FUNCTION__, filepath.c_str());
		return false;
	}

	time_t modtime = (time_t)(info.modify_time / SDL_NS_PER_SECOND);
	struct tm* t = localtime(&modtime);
	if(!t)
	{
		Con_Printf("%s - Failed to get file write date for '%s'.\n", __FUNCTION__, filepath.c_str());
		return false;
	}

	dateinfo.year = t->tm_year + 1900;
	dateinfo.month = t->tm_mon + 1;
	dateinfo.day = t->tm_mday;
	dateinfo.hour = t->tm_hour;
	dateinfo.minute = t->tm_min;
	dateinfo.second = t->tm_sec;

	return true;
}

//=============================================
// @brief Returns the game directory name
//
//=============================================
const Char* FL_GetGameDirectory( void )
{
	return ens.gamedir.c_str();
}

//=============================================
// @brief Returns a pointer to the file interface function table
//
//=============================================
file_interface_t& FL_GetInterface( void )
{
	return ENGINE_FILE_FUNCTIONS;
}
