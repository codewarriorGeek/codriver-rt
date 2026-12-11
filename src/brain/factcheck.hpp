/* The brain's fact check: what the language model may say about numbers.
 *
 * Every number in an answer must appear in the facts from the QNX services
 * with the same unit ("45 minutes" does not pass for "45 hours"), number
 * words ("nine") are refused, and the answer must state the key fact of the
 * tool it answers (for driving time: the time left, not another clock).
 * What it does not check: words without numbers ("diesel available").
 * Header-only so the host tests (tests/test_factcheck.cpp) use the same code. */
#pragma once

#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace fc {

/* The numbers in s, in order ("1,200" counts as 1200; Spanish "1.060" is 1060),
 * each with the position just after it. */
inline std::vector<std::pair<std::string, size_t>> numbers_at(const std::string &s)
{
    std::vector<std::pair<std::string, size_t>> out;
    for (size_t i = 0; i < s.size();) {
        if (isdigit((unsigned char)s[i])) {
            size_t j = i;
            while (j < s.size() && (isdigit((unsigned char)s[j]) ||
                                    ((s[j] == '.' || s[j] == ',') && j + 1 < s.size() && isdigit((unsigned char)s[j + 1]))))
                j++;
            std::string n = s.substr(i, j - i);
            n.erase(std::remove(n.begin(), n.end(), ','), n.end());
            size_t d = n.find('.');
            if (d != std::string::npos && d > 0 && d <= 3 && n.size() - d - 1 == 3 && n.find('.', d + 1) == std::string::npos)
                n.erase(d, 1);
            out.push_back({n, j});
            i = j;
        } else {
            i++;
        }
    }
    return out;
}

inline std::vector<std::string> numbers_in(const std::string &s)
{
    std::vector<std::string> out;
    for (auto &p : numbers_at(s))
        out.push_back(p.first);
    return out;
}

/* lower-case word starting at i (ASCII letters and UTF-8 bytes); i moves past it */
inline std::string word_at(const std::string &s, size_t &i)
{
    while (i < s.size() && (s[i] == ' ' || s[i] == '-' || s[i] == '\t'))
        i++;
    std::string w;
    while (i < s.size() && (isalpha((unsigned char)s[i]) || ((unsigned char)s[i] & 0x80)))
        w += (char)tolower((unsigned char)s[i++]);
    return w;
}

/* The unit written after a number ending at position e, normalised:
 * h, min, mi, mph, mpg, pct, rpm, or "" when there is none. */
inline std::string unit_after(const std::string &s, size_t e)
{
    size_t i = e;
    if (i < s.size() && s[i] == '%')
        return "pct";
    std::string w = word_at(s, i);
    static const std::set<std::string> H = {"hour", "hours", "hr", "hrs", "h", "hora", "horas"};
    static const std::set<std::string> MIN = {"minute", "minutes", "min", "mins", "minuto", "minutos"};
    static const std::set<std::string> MI = {"mile", "miles", "mi", "milla", "millas"};
    if (H.count(w))
        return "h";
    if (MIN.count(w))
        return "min";
    if (w == "percent" || w == "per") {
        size_t k = i;
        if (w == "percent" || word_at(s, k) == "cent")
            return "pct";
    }
    if (w == "por") {
        size_t k = i;
        if (word_at(s, k) == "ciento")
            return "pct";
    }
    if (w == "mph" || w == "mpg" || w == "rpm")
        return w;
    if (MI.count(w)) {
        size_t k = i;
        std::string a = word_at(s, k);
        if (a == "per" || a == "por") {
            std::string b = word_at(s, k);
            if (b == "hour" || b == "hora")
                return "mph";
            if (b == "gallon" || b.rfind("gal", 0) == 0)
                return "mpg";
        }
        return "mi";
    }
    return "";
}

/* "number|unit" for every number in s */
inline std::set<std::string> pairs_in(const std::string &s)
{
    std::set<std::string> out;
    for (auto &p : numbers_at(s))
        out.insert(p.first + "|" + unit_after(s, p.second));
    return out;
}

/* a number written as a word, which would get past a digits-only check */
inline bool number_word(const std::string &s, std::string *w)
{
    static const std::set<std::string> W = {
        "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve", "thirteen",
        "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen", "twenty", "thirty", "forty", "fifty",
        "sixty", "seventy", "eighty", "ninety", "hundred", "thousand", "dos", "tres", "cuatro", "cinco", "seis",
        "siete", "ocho", "nueve", "diez", "veinte", "treinta", "cuarenta", "cincuenta", "sesenta", "setenta",
        "ochenta", "noventa", "cien", "ciento", "mil"};
    size_t i = 0;
    std::string prev;
    while (i < s.size()) {
        std::string x = word_at(s, i);
        if (x.empty()) {
            i++;
            continue;
        }
        if (W.count(x) && !(x == "ciento" && prev == "por")) {   /* "por ciento" is a unit */
            *w = x;
            return true;
        }
        prev = x;
    }
    return false;
}

struct Facts {
    std::set<std::string> numbers, pairs;          /* from the facts text */
    std::vector<std::set<std::string>> key;        /* alternatives: one set must all be stated */
    void add(const std::string &text)
    {
        for (auto &n : numbers_in(text))
            numbers.insert(n);
        for (auto &p : pairs_in(text))
            pairs.insert(p);
    }
};

/* Checks a piece of an answer. Returns false with *why on the first problem. */
inline bool clause_ok(const std::string &c, const Facts &f, std::string *why)
{
    std::string w;
    if (number_word(c, &w)) {
        *why = "number word \"" + w + "\"";
        return false;
    }
    for (auto &p : numbers_at(c)) {
        if (!f.numbers.count(p.first)) {
            *why = "number " + p.first + " is not in the facts";
            return false;
        }
        std::string u = unit_after(c, p.second);
        if (!u.empty() && !f.pairs.count(p.first + "|" + u)) {
            *why = "number " + p.first + " with unit " + u + " is not in the facts";
            return false;
        }
    }
    return true;
}

/* Whether text so far states one of the key alternatives (true when there is no key). */
inline bool key_stated(const std::string &text, const Facts &f)
{
    if (f.key.empty())
        return true;
    std::set<std::string> got = pairs_in(text);
    for (auto &n : numbers_in(text))
        got.insert(n + "|*");
    for (auto &alt : f.key) {
        bool all = true;
        for (auto &k : alt) {
            bool unitless = k.size() > 0 && k.back() == '|';
            all = all && (got.count(k) || (unitless && got.count(k + "*")));
        }
        if (all)
            return true;
    }
    return false;
}

} // namespace fc
