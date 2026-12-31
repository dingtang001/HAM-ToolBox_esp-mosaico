// SPDX-License-Identifier: Apache-2.0
#include "ham_sat_event.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static char lower_ascii(char ch)
{
    return (char)tolower((unsigned char)ch);
}

static const char *find_ci(const char *text, size_t length, const char *needle)
{
    if (!text || !needle || !needle[0] || length < strlen(needle)) return NULL;
    const size_t needle_len = strlen(needle);
    for (size_t i = 0; i + needle_len <= length; ++i) {
        size_t j = 0;
        while (j < needle_len &&
                lower_ascii(text[i + j]) == lower_ascii(needle[j])) ++j;
        if (j == needle_len) return text + i;
    }
    return NULL;
}

static bool contains_ci(const char *text, size_t length, const char *needle)
{
    return find_ci(text, length, needle) != NULL;
}

static void copy_span(char *out, size_t capacity, const char *begin, const char *end)
{
    if (!out || capacity == 0) return;
    if (!begin || !end || end <= begin) {
        out[0] = '\0';
        return;
    }
    size_t length = (size_t)(end - begin);
    while (length > 0 && isspace((unsigned char)begin[0])) {
        begin++;
        length--;
    }
    while (length > 0 && isspace((unsigned char)begin[length - 1])) length--;
    if (length >= capacity) length = capacity - 1;
    memcpy(out, begin, length);
    out[length] = '\0';
}

static bool extract_tag(const char *item, size_t item_len, const char *tag,
                        char *out, size_t capacity)
{
    const char *start = find_ci(item, item_len, tag);
    if (!start) return false;
    start += strlen(tag);
    const size_t remaining = item_len - (size_t)(start - item);
    const char *end = find_ci(start, remaining, "</");
    if (!end) return false;
    const char *close = find_ci(end, remaining - (size_t)(end - start), ">");
    if (!close) return false;
    while (start < end && isspace((unsigned char)*start)) start++;
    if ((size_t)(end - start) >= 12 &&
            strncmp(start, "<![CDATA[", 9) == 0) start += 9;
    while (end > start && isspace((unsigned char)end[-1])) end--;
    if (end - start >= 3 && strncmp(end - 3, "]]>", 3) == 0) end -= 3;
    copy_span(out, capacity, start, end);
    return true;
}

static int month_number(const char *name, size_t length)
{
    static const char *const months[] = {
        "january", "february", "march", "april", "may", "june",
        "july", "august", "september", "october", "november", "december",
    };
    if (length < 3 || length > 9) return 0;
    for (int i = 0; i < 12; ++i) {
        const size_t full = strlen(months[i]);
        bool match = true;
        for (size_t j = 0; j < length; ++j) {
            if (j >= full || lower_ascii(name[j]) != months[i][j]) {
                match = false;
                break;
            }
        }
        if (match) return i + 1;
    }
    return 0;
}

static int month_from_word(const char *word, size_t length)
{
    if (length == 3) {
        static const char *const short_months[] = {
            "jan", "feb", "mar", "apr", "may", "jun",
            "jul", "aug", "sep", "oct", "nov", "dec",
        };
        for (int i = 0; i < 12; ++i) {
            if (lower_ascii(word[0]) == short_months[i][0] &&
                    lower_ascii(word[1]) == short_months[i][1] &&
                    lower_ascii(word[2]) == short_months[i][2]) return i + 1;
        }
    }
    return month_number(word, length);
}

static int64_t days_from_civil(int year, int month, int day)
{
    year -= month <= 2 ? 1 : 0;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = (unsigned)(year - era * 400);
    const unsigned doy = (unsigned)((153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 +
                                    day - 1);
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

static int64_t utc_unix(int year, int month, int day, int hour, int minute, int second)
{
    if (year < 2000 || year > 2100 || month < 1 || month > 12 ||
            day < 1 || day > 31 || hour < 0 || hour > 23 ||
            minute < 0 || minute > 59 || second < 0 || second > 60) return 0;
    return days_from_civil(year, month, day) * 86400LL +
           hour * 3600LL + minute * 60LL + second;
}

static int utc_year_from_unix(int64_t unix_sec)
{
    int64_t z = unix_sec / 86400LL + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int year = (int)yoe + (int)era * 400;
    const unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    const int mp = (int)((5u * doy + 2u) / 153u);
    const int month = mp < 10 ? mp + 3 : mp - 9;
    year += month <= 2 ? 1 : 0;
    return year;
}

static int64_t parse_rfc1123(const char *text)
{
    if (!text) return 0;
    char weekday[8] = {0}, month_word[12] = {0};
    int day = 0, year = 0, hour = 0, minute = 0, second = 0;
    if (sscanf(text, "%7[^,], %d %11s %d %d:%d:%d",
               weekday, &day, month_word, &year, &hour, &minute, &second) != 7)
        return 0;
    const int month = month_from_word(month_word, strlen(month_word));
    return utc_unix(year, month, day, hour, minute, second);
}

static bool parse_end_time(const char *description, int64_t announced,
                           int64_t *end_unix)
{
    if (!description || !end_unix) return false;
    const size_t length = strlen(description);
    static const char *const endings[] = {
        "to end", "will end", "ending", "ends",
    };
    const char *cursor = NULL;
    const char *phrase = NULL;
    for (size_t i = 0; i < sizeof(endings) / sizeof(endings[0]); ++i) {
        cursor = find_ci(description, length, endings[i]);
        if (cursor) {
            phrase = endings[i];
            break;
        }
    }
    if (!cursor || !phrase) return false;
    cursor += strlen(phrase);
    const char *limit = description + length;
    int month = 0, day = 0, year = 0, hour = 0, minute = 0;
    while (cursor < limit && !month) {
        if (!isalpha((unsigned char)*cursor)) {
            cursor++;
            continue;
        }
        const char *word = cursor;
        while (cursor < limit && isalpha((unsigned char)*cursor)) cursor++;
        month = month_number(word, (size_t)(cursor - word));
    }
    if (!month) return false;
    while (cursor < limit && !isdigit((unsigned char)*cursor)) cursor++;
    if (cursor >= limit) return false;
    while (cursor < limit && isdigit((unsigned char)*cursor)) {
        day = day * 10 + (*cursor++ - '0');
    }
    while (cursor < limit && (isspace((unsigned char)*cursor) || *cursor == ',')) cursor++;
    if (cursor + 4 <= limit && isdigit((unsigned char)cursor[0]) &&
            isdigit((unsigned char)cursor[1]) && isdigit((unsigned char)cursor[2]) &&
            isdigit((unsigned char)cursor[3])) {
        year = (cursor[0] - '0') * 1000 + (cursor[1] - '0') * 100 +
               (cursor[2] - '0') * 10 + (cursor[3] - '0');
    }
    while (cursor < limit && !isdigit((unsigned char)*cursor)) cursor++;
    if (cursor + 5 > limit || !isdigit((unsigned char)cursor[0]) ||
            !isdigit((unsigned char)cursor[1]) || cursor[2] != ':' ||
            !isdigit((unsigned char)cursor[3]) || !isdigit((unsigned char)cursor[4]))
        return false;
    hour = (cursor[0] - '0') * 10 + cursor[1] - '0';
    minute = (cursor[3] - '0') * 10 + cursor[4] - '0';
    if (year == 0) {
        year = utc_year_from_unix(announced);
    }
    int64_t end = utc_unix(year, month, day, hour, minute, 0);
    if (end > 0 && end < announced - 180LL * 86400LL) {
        end = utc_unix(year + 1, month, day, hour, minute, 0);
    }
    if (end <= announced) return false;
    *end_unix = end;
    return true;
}

size_t ham_sat_events_parse_ariss_rss(const char *rss, size_t length,
                                      ham_sat_event_t *out, size_t max_events)
{
    if (!rss || !out || max_events == 0) return 0;
    size_t count = 0;
    const char *cursor = rss;
    const char *limit = rss + length;
    while (cursor < limit && count < max_events) {
        const char *item = find_ci(cursor, (size_t)(limit - cursor), "<item>");
        if (!item) break;
        item += strlen("<item>");
        const char *item_end = find_ci(item, (size_t)(limit - item), "</item>");
        if (!item_end) break;
        const size_t item_len = (size_t)(item_end - item);
        char title[160] = {0}, pub_date[64] = {0}, description[2048] = {0};
        cursor = item_end + strlen("</item>");
        if (!extract_tag(item, item_len, "<title>", title, sizeof(title)) ||
                !contains_ci(title, strlen(title), "sstv") ||
                !extract_tag(item, item_len, "<pubdate>", pub_date, sizeof(pub_date)) ||
                !extract_tag(item, item_len, "<description>", description,
                             sizeof(description))) continue;
        const int64_t announced = parse_rfc1123(pub_date);
        int64_t end = 0;
        if (announced <= 0 || !parse_end_time(description, announced, &end)) continue;
        bool merged = false;
        for (size_t i = 0; i < count; ++i) {
            if (out[i].norad == 25544 && out[i].end_unix == end) {
                if (announced > out[i].announced_unix) out[i].announced_unix = announced;
                merged = true;
                break;
            }
        }
        if (merged) continue;
        ham_sat_event_t *event = &out[count++];
        memset(event, 0, sizeof(*event));
        event->norad = 25544;
        event->announced_unix = announced;
        event->end_unix = end;
        strcpy(event->satellite, "ISS");
    }
    return count;
}

bool ham_sat_event_active(const ham_sat_event_t *event, int64_t now_unix)
{
    return event && event->norad != 0 && event->announced_unix > 0 &&
           event->end_unix > event->announced_unix &&
           now_unix >= event->announced_unix && now_unix < event->end_unix;
}
