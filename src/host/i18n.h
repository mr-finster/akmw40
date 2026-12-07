#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace tr {
enum class lang : int { en, ko, ja, zh_hans, zh_hant, es, pt_br, fr, ru, de, it, pl, tr, pseudo };
constexpr int LANGS = 14;
constexpr int REAL_LANGS = 13;
struct lang_info
{
	lang l;
	const char *code;
	const char *name;
	bool cjk;
};
const lang_info &info(lang l);

struct text
{
	uint16_t id;
	operator std::string() const;
	const char *c_str() const;
	bool operator==(const text &o) const { return id == o.id; }
	bool operator!=(const text &o) const { return id != o.id; }
};
const char *get(text t);
const char *get(text t, lang l);

using with = std::initializer_list<std::pair<const char *, std::string>>;
std::string fill(text t, with w);
std::string fill(const std::string &tmpl, with w);

struct line
{
	int id = -1;
	std::string raw;
	std::vector<std::pair<std::string, line>> args;
	line() = default;
	line(text t) : id(t.id) {}
	line(text t, std::initializer_list<std::pair<const char *, line>> a);
	line(const std::string &s) : raw(s) {}
	line(const char *s) : raw(s) {}
	bool empty() const { return id < 0 && raw.empty(); }
	void clear() { *this = line(); }
	std::string str() const;
	std::string en() const;
	std::string in(lang l) const;
	bool operator==(text t) const { return id == t.id; }
};

struct choice
{
	int i = 0;
	bool automatic() const { return i == 0; }
	lang l() const { return lang(i - 1); }
	static choice of(lang l) { return { int(l) + 1 }; }
	bool operator==(const choice &o) const { return i == o.i; }
};
constexpr int CHOICES = 1 + REAL_LANGS;
const char *choice_key(choice c);
bool choice_from(const std::string &key, choice &c);
std::string choice_name(choice c);
choice step(choice c, int d);
lang system();
void set_system_locales(const std::vector<std::pair<std::string, std::string>> &locales);
lang from_locale(const char *language, const char *country);
bool from_locale_known(const char *language);
lang resolve(choice c);
void set(lang l);
lang current();
const char *code(lang l);
bool cjk();

struct entry { uint16_t id; const char *text; };
namespace data {
extern const char *const KEY[];
extern const char *const EN[];
extern const size_t COUNT;
extern const entry *const TABLE[];
extern const size_t TABLE_COUNT[];
}
int find(const char *key);
std::vector<std::string> check();
std::vector<std::string> places(const char *t);
std::string pseudo(const std::string &english);

}
