#pragma once
// A small JSON reader and writer, portable (no Windows, no ReShade, no socket): the ONE every Link piece reads JSON with
// - the add-on's game side (gamelink_rules.h: the daemon's messages, the link file) and a provider's tool rules
// (runners/redengine/common/link_tools.hpp: a call's args). The caller bounds the size; the depth is bounded here (16).
//   Json, parse()      a value, and the reader of one
//   quote(), dump()    a JSON string; a value written back as JSON (a call's args, for the provider)
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace link_json
{
	struct Json
	{
		struct Member; // a key and its value, defined below Json: a std::pair<std::string, Json> here asks for Json
		               // complete (clang with libstdc++ 13 and 14 refuses it), a vector of a type declared here does not
		enum Kind
		{
			Null,
			Bool,
			Number,
			String,
			Array,
			Object
		} kind = Null;
		bool b = false;
		double n = 0;
		std::string s;
		std::vector<Json> items;
		std::vector<Member> members;

		/// The member `key`; nullptr when this is no object or has no such member.
		const Json *get(const char *key) const;
		/// The member `key` when it is a string; nullptr otherwise.
		const std::string *str(const char *key) const
		{
			const Json *v = get(key);
			return v != nullptr && v->kind == String ? &v->s : nullptr;
		}
		/// The member `key` when it is a number.
		bool num(const char *key, double &out) const
		{
			const Json *v = get(key);
			if (v == nullptr || v->kind != Number)
				return false;
			out = v->n;
			return true;
		}
		/// The member `key` is `true` (absent, or anything else, is false).
		bool flag(const char *key) const
		{
			const Json *v = get(key);
			return v != nullptr && v->kind == Bool && v->b;
		}
	};

	struct Json::Member
	{
		std::string first;
		Json second;
		Member(std::string key, Json value) : first(std::move(key)), second(std::move(value)) {}
	};

	inline const Json *Json::get(const char *key) const
	{
		if (kind != Object)
			return nullptr;
		for (const auto &m : members)
			if (m.first == key)
				return &m.second;
		return nullptr;
	}

	class JsonReader
	{
	public:
		JsonReader(const char *p, const char *end) : m_p(p), m_end(end) {}

		bool document(Json &out)
		{
			if (!value(out, 0))
				return false;
			space();
			return m_p == m_end;
		}

	private:
		static constexpr int kMaxDepth = 16;
		const char *m_p, *m_end;

		void space()
		{
			while (m_p < m_end && (*m_p == ' ' || *m_p == '\t' || *m_p == '\n' || *m_p == '\r'))
				++m_p;
		}
		bool literal(const char *word)
		{
			for (const char *w = word; *w != 0; ++w, ++m_p)
				if (m_p >= m_end || *m_p != *w)
					return false;
			return true;
		}
		static void utf8(std::string &s, uint32_t c)
		{
			if (c < 0x80)
				s += char(c);
			else if (c < 0x800)
			{
				s += char(0xC0 | (c >> 6));
				s += char(0x80 | (c & 0x3F));
			}
			else if (c < 0x10000)
			{
				s += char(0xE0 | (c >> 12));
				s += char(0x80 | ((c >> 6) & 0x3F));
				s += char(0x80 | (c & 0x3F));
			}
			else
			{
				s += char(0xF0 | (c >> 18));
				s += char(0x80 | ((c >> 12) & 0x3F));
				s += char(0x80 | ((c >> 6) & 0x3F));
				s += char(0x80 | (c & 0x3F));
			}
		}
		bool hex4(uint32_t &out)
		{
			out = 0;
			for (int i = 0; i < 4; ++i, ++m_p)
			{
				if (m_p >= m_end)
					return false;
				const char c = *m_p;
				out <<= 4;
				if (c >= '0' && c <= '9')
					out |= uint32_t(c - '0');
				else if (c >= 'a' && c <= 'f')
					out |= uint32_t(c - 'a' + 10);
				else if (c >= 'A' && c <= 'F')
					out |= uint32_t(c - 'A' + 10);
				else
					return false;
			}
			return true;
		}
		bool string(std::string &out)
		{
			if (m_p >= m_end || *m_p != '"')
				return false;
			++m_p;
			while (m_p < m_end)
			{
				const unsigned char c = static_cast<unsigned char>(*m_p++);
				if (c == '"')
					return true;
				if (c < 0x20)
					return false;
				if (c != '\\')
				{
					out += char(c);
					continue;
				}
				if (m_p >= m_end)
					return false;
				const char e = *m_p++;
				switch (e)
				{
				case '"': out += '"'; break;
				case '\\': out += '\\'; break;
				case '/': out += '/'; break;
				case 'b': out += '\b'; break;
				case 'f': out += '\f'; break;
				case 'n': out += '\n'; break;
				case 'r': out += '\r'; break;
				case 't': out += '\t'; break;
				case 'u':
				{
					uint32_t u;
					if (!hex4(u))
						return false;
					if (u >= 0xD800 && u <= 0xDBFF)
					{
						uint32_t lo;
						if (m_end - m_p < 6 || m_p[0] != '\\' || m_p[1] != 'u')
							return false;
						m_p += 2;
						if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF)
							return false;
						u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
					}
					else if (u >= 0xDC00 && u <= 0xDFFF)
						return false;
					utf8(out, u);
					break;
				}
				default: return false;
				}
			}
			return false;
		}
		bool number(double &out)
		{
			const char *start = m_p;
			if (m_p < m_end && *m_p == '-')
				++m_p;
			if (m_p >= m_end || *m_p < '0' || *m_p > '9')
				return false;
			while (m_p < m_end && ((*m_p >= '0' && *m_p <= '9') || *m_p == '.' || *m_p == 'e' || *m_p == 'E' || *m_p == '+' || *m_p == '-'))
				++m_p;
			// from_chars, never strtod: a game may have set a locale whose decimal mark is a comma
			const auto r = std::from_chars(start, m_p, out);
			return r.ec == std::errc() && r.ptr == m_p && std::isfinite(out);
		}
		bool value(Json &out, int depth)
		{
			if (depth > kMaxDepth)
				return false;
			space();
			if (m_p >= m_end)
				return false;
			switch (*m_p)
			{
			case 'n': out.kind = Json::Null; return literal("null");
			case 't': out.kind = Json::Bool; out.b = true; return literal("true");
			case 'f': out.kind = Json::Bool; out.b = false; return literal("false");
			case '"': out.kind = Json::String; return string(out.s);
			case '[':
			{
				out.kind = Json::Array;
				++m_p;
				space();
				if (m_p < m_end && *m_p == ']')
				{
					++m_p;
					return true;
				}
				for (;;)
				{
					out.items.emplace_back();
					if (!value(out.items.back(), depth + 1))
						return false;
					space();
					if (m_p >= m_end)
						return false;
					if (*m_p == ']')
					{
						++m_p;
						return true;
					}
					if (*m_p++ != ',')
						return false;
				}
			}
			case '{':
			{
				out.kind = Json::Object;
				++m_p;
				space();
				if (m_p < m_end && *m_p == '}')
				{
					++m_p;
					return true;
				}
				for (;;)
				{
					space();
					std::string key;
					if (!string(key))
						return false;
					space();
					if (m_p >= m_end || *m_p++ != ':')
						return false;
					out.members.emplace_back(std::move(key), Json());
					if (!value(out.members.back().second, depth + 1))
						return false;
					space();
					if (m_p >= m_end)
						return false;
					if (*m_p == '}')
					{
						++m_p;
						return true;
					}
					if (*m_p++ != ',')
						return false;
				}
			}
			default: out.kind = Json::Number; return number(out.n);
			}
		}
	};

	/// `text` as one JSON value (nothing after it but white space). False: not JSON, or nested deeper than 16.
	inline bool parse(const std::string &text, Json &out)
	{
		out = Json();
		JsonReader r(text.data(), text.data() + text.size());
		return r.document(out);
	}

	/// `s` as a JSON string, quotes included.
	inline std::string quote(const std::string &s)
	{
		std::string out = "\"";
		for (const char ch : s)
		{
			const unsigned char c = static_cast<unsigned char>(ch);
			if (c == '"' || c == '\\')
			{
				out += '\\';
				out += char(c);
			}
			else if (c < 0x20)
			{
				char u[8];
				std::snprintf(u, sizeof u, "\\u%04x", c);
				out += u;
			}
			else
				out += char(c);
		}
		return out + "\"";
	}

	/// `v` written back as JSON: what was read, in its order (a key twice stays twice); a number in its shortest form
	/// that reads back the same, and one that is not finite (read from 1e999) as null, never a word JSON has not.
	inline void dump(const Json &v, std::string &out)
	{
		switch (v.kind)
		{
		case Json::Null:
			out += "null";
			break;
		case Json::Bool:
			out += v.b ? "true" : "false";
			break;
		case Json::Number:
		{
			char b[40];
			const auto r = std::to_chars(b, b + sizeof b, v.n);
			out += std::isfinite(v.n) && r.ec == std::errc() ? std::string(b, r.ptr) : std::string("null");
			break;
		}
		case Json::String:
			out += quote(v.s);
			break;
		case Json::Array:
			out += '[';
			for (size_t i = 0; i < v.items.size(); ++i)
			{
				if (i > 0)
					out += ',';
				dump(v.items[i], out);
			}
			out += ']';
			break;
		case Json::Object:
			out += '{';
			for (size_t i = 0; i < v.members.size(); ++i)
			{
				if (i > 0)
					out += ',';
				out += quote(v.members[i].first) + ':';
				dump(v.members[i].second, out);
			}
			out += '}';
			break;
		}
	}
	inline std::string dump(const Json &v)
	{
		std::string out;
		dump(v, out);
		return out;
	}
} // namespace link_json
