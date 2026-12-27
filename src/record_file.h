#pragma once
// A file a provider on the pipe reads one record of ours from: her star's place (the S line, gather_rules.h) or her size
// (the Z line, size_rules.h). The provider makes it and names it; it is opened, never made, and kept open: each change is
// one write of the whole record, a few microseconds of the present thread - a new file renamed over the old one took
// 1-15 ms.
#include "log.h"
#include <windows.h>
#include <string>

class RecordFile
{
public:
	~RecordFile() { close(); }

	/// The file the provider named last (`rev`: it named one; a path of nothing: none any more), and in it what is so now.
	/// `what` is for the log.
	void update(unsigned rev, const std::string &path, const std::string &record, const char *what)
	{
		if (rev != m_rev)
		{
			m_rev = rev;
			close();
			m_said.clear();
			if (path.empty())
				return;
			m_file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (m_file == INVALID_HANDLE_VALUE)
				logf("link: %s cannot go into %s (error %lu)", what, path.c_str(), GetLastError());
		}
		if (m_file == INVALID_HANDLE_VALUE || record == m_said)
			return;
		OVERLAPPED at = {}; // from the start
		DWORD wrote = 0;
		if (WriteFile(m_file, record.data(), DWORD(record.size()), &wrote, &at) && wrote == record.size())
			m_said = record;
	}

private:
	void close()
	{
		if (m_file != INVALID_HANDLE_VALUE)
			CloseHandle(m_file);
		m_file = INVALID_HANDLE_VALUE;
	}

	HANDLE m_file = INVALID_HANDLE_VALUE;
	unsigned m_rev = 0;
	std::string m_said;
};
