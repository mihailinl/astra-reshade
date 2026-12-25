#pragma once
// The file a provider on the pipe reads her star's place from (gather_rules.h has its record). The provider makes it and
// names it (the S line); it is opened, never made, and kept open: each change is one write of the whole record, a few
// microseconds of the present thread - a new file renamed over the old one took 1-15 ms.
#include "gather_rules.h"
#include "log.h"
#include "provider.h"
#include <windows.h>
#include <string>

class GatherFile
{
public:
	~GatherFile() { close(); }

	/// Once a frame: the file the provider named last, and in it what is so now.
	void update(int64_t now)
	{
		provider::State &ps = provider::state();
		if (!ps.gathers)
			return;
		std::string path;
		if (const unsigned rev = ps.gather_file(path); rev != m_rev)
		{
			m_rev = rev;
			close();
			m_said.clear();
			m_file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
			if (const DWORD error = GetLastError(); m_file == INVALID_HANDLE_VALUE)
				logf("link: her star's place cannot go into %s (error %lu)", gather_rules::name_of(path).c_str(), error);
		}
		if (m_file == INVALID_HANDLE_VALUE)
			return;
		const std::string record = gather_rules::record(ps.gather_now(now));
		if (record == m_said)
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
