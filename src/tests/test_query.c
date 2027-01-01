#include "fsearch_database_entry.h"
#include <glib.h>
#include <locale.h>
#include <stdlib.h>

#include <src/fsearch_limits.h>
#include <src/fsearch_query.h>

typedef struct QueryTest {
    const char *needle;
    const char *haystack;
    bool is_dir;
    off_t size;
    FsearchQueryFlags flags;
    bool result;
} QueryTest;

static void
test_query(QueryTest *t) {
    FsearchFilterManager *manager = fsearch_filter_manager_new_with_defaults();

    FsearchQuery *q = fsearch_query_new(t->needle, NULL, manager, t->flags, "debug_query");

    FsearchDatabaseIndexPropertyFlags flags = DATABASE_INDEX_PROPERTY_FLAG_SIZE;
    FsearchDatabaseEntry *entry = NULL;
    if (g_str_has_prefix(t->haystack, "/")) {
        const char *haystack = t->haystack + 1;
        g_auto(GStrv)
            names = g_strsplit(haystack, "/", -1);
        const guint names_len = g_strv_length(names);

        entry = db_entry_new(flags, "", NULL, DATABASE_ENTRY_TYPE_FOLDER);

        if (names_len > 0) {
            for (int i = 0; i < names_len - 1; i++) {
                FsearchDatabaseEntry *old = entry;
                entry = db_entry_new(flags, names[i], old, DATABASE_ENTRY_TYPE_FOLDER);
            }
            FsearchDatabaseEntry *old = entry;
            entry = db_entry_new_with_attributes(flags,
                                                 names[names_len - 1],
                                                 old,
                                                 t->is_dir ? DATABASE_ENTRY_TYPE_FOLDER : DATABASE_ENTRY_TYPE_FILE,
                                                 DATABASE_INDEX_PROPERTY_SIZE,
                                                 t->size,
                                                 DATABASE_INDEX_PROPERTY_NONE);
        }
    }
    else {
        entry = db_entry_new_with_attributes(flags,
                                             t->haystack,
                                             NULL,
                                             t->is_dir ? DATABASE_ENTRY_TYPE_FOLDER : DATABASE_ENTRY_TYPE_FILE,
                                             DATABASE_INDEX_PROPERTY_SIZE,
                                             t->size,
                                             DATABASE_INDEX_PROPERTY_NONE);
    }

    FsearchQueryMatchData *match_data = fsearch_query_match_data_new(NULL, NULL);
    fsearch_query_match_data_set_entry(match_data, entry);

    const bool found = fsearch_query_match(q, match_data);
    g_clear_pointer(&manager, fsearch_filter_manager_unref);
    g_clear_pointer(&q, fsearch_query_unref);
    g_clear_pointer(&match_data, fsearch_query_match_data_free);
    g_clear_pointer(&entry, db_entry_free_full);

    if (found != t->result) {
        g_printerr("[%s] should%s match [name:%s, size:%zd]\n",
                   t->needle,
                   t->result ? "" : " NOT",
                   t->haystack,
                   t->size);
    }
    g_assert_true(found == t->result);
}

static bool
set_locale(const char *locale) {
    char *current_locale = setlocale(LC_CTYPE, NULL);

    if (strcmp(locale, current_locale) != 0) {
        setlocale(LC_CTYPE, locale);
        current_locale = setlocale(LC_CTYPE, NULL);

        if (strncmp(current_locale, locale, 2) != 0) {
            g_printerr("Failed to set locale to %s. Skipping test.\n", locale);
            return false;
        }
    }
    return true;
}

static void
test_main(void) {
    if (set_locale("en_US.UTF-8")) {
        QueryTest main_tests[] = {
            // Mismatches
            {"i j l", "I J K", false, 0, 0, false},
            {"i", "j", false, 0, 0, false},
            {"i", "ı", false, 0, 0, false},
            {"abc", "ab_c", false, 0, 0, false},

            {"é", "e", false, 0, 0, false},
            {"ó", "o", false, 0, 0, false},
            {"å", "a", false, 0, 0, false},

            // ensure that we don't match turkic "i" mappings
            {"ı", "i", false, 0, 0, false},
            {"ı", "I", false, 0, 0, false},
            {"i", "ı", false, 0, 0, false},
            {"i", "İ", false, 0, 0, false},
            {"I", "ı", false, 0, 0, false},
            {"İ", "i", false, 0, 0, false},
            // wildcards
            {"?", "aa", false, 0, 0, false},
            {"*.txt", "testtxt", false, 0, 0, false},
            // regex
            {"^a", "ba", false, 0, QUERY_FLAG_REGEX, false},
            // match case
            {"a", "A", false, 0, QUERY_FLAG_MATCH_CASE, false},
            // auto match case
            {"A", "a", false, 0, QUERY_FLAG_AUTO_MATCH_CASE, false},

            // Matches
            {"é", "É", false, 0, 0, true},
            {"ó", "Ó", false, 0, 0, true},
            {"å", "Å", false, 0, 0, true},
            {"É", "é", false, 0, 0, true},
            {"Ó", "Ó", false, 0, 0, true},
            {"Å", "å", false, 0, 0, true},

            {"ﬀ", "affe", false, 0, 0, true},
            {"i", "I J K", false, 0, 0, true},
            {"j i", "I J K", false, 0, 0, true},
            {"i j", "İIäój", false, 0, 0, true},
            {"abc", "abcdef", false, 0, 0, true},
            {"ab cd", "abcdef", false, 0, 0, true},
            // wildcards
            {"?", "ı", false, 0, 0, true},
            {"*c*f", "abcdef", false, 0, 0, true},
            {"ab*ef", "abcdef", false, 0, 0, true},
            {"abc?ef", "abcdef", false, 0, 0, true},
            // regex
            {"^b", "ba", false, 0, QUERY_FLAG_REGEX, true},
            {"^B", "ba", false, 0, QUERY_FLAG_REGEX, true},
            // match case
            {"a", "a", false, 0, QUERY_FLAG_MATCH_CASE, true},
            // auto match case
            {"A", "A", false, 0, QUERY_FLAG_AUTO_MATCH_CASE, true},

            // boolean logic
            {"a && (b || c)", "ab", false, 0, 0, true},
            {"a && (b || c)", "ac", false, 0, 0, true},
            {"a && (b || c)", "ad", false, 0, 0, false},
            {"a && (b || c)", "bc", false, 0, 0, false},
            {"a && (b || c || d || e)", "ae", false, 0, 0, true},
            {"a && (b || (c && d))", "bc", false, 0, 0, false},
            {"a && (b || (c && d))", "ac", false, 0, 0, false},
            {"a && (b || (c && d))", "bcd", false, 0, 0, false},
            {"a && (b || (c && d))", "acd", false, 0, 0, true},
            {"a && (b || (c && d))", "ab", false, 0, 0, true},
            {"!a", "b", false, 0, 0, true},
            {"!b", "b", false, 0, 0, false},
            {"!!b", "b", false, 0, 0, true},
            {"a && !(b || c)", "abc", false, 0, 0, false},
            {"a && !(b || !c)", "ac", false, 0, 0, true},
            {"a && !(b || !c)", "ac", false, 0, 0, true},
            {"a (b || c)", "ac", false, 0, 0, true},
            {"a (b || c)", "ab", false, 0, 0, true},
            {"a (b || c)", "a", false, 0, 0, false},
            {"a (b || c)", "b", false, 0, 0, false},
            {"a (b || c)", "c", false, 0, 0, false},
            {"a (b || c)", "bc", false, 0, 0, false},
            // implicit AND in front of an open bracket must not be added twice
            {"a b (c || d)", "abc", false, 0, 0, true},
            {"a b (c || d)", "abd", false, 0, 0, true},
            {"a b (c || d)", "ab", false, 0, 0, false},
            {"a b (c || d)", "cd", false, 0, 0, false},
            {"a b (c || d)", "acd", false, 0, 0, false},
            {"a b c (d || e)", "abcd", false, 0, 0, true},
            {"a b c (d || e)", "bcde", false, 0, 0, false},
            // same for a bracketed sub-expression behind a modifier
            {"a || b case:(c)", "a", false, 0, 0, true},
            {"a || b case:(c)", "bc", false, 0, 0, true},
            {"a || b case:(c)", "b", false, 0, 0, false},
            {"a || b case:(c)", "c", false, 0, 0, false},
            {"a || b case:(c)", "z", false, 0, 0, false},
            {"a b path:(c || d)", "abc", false, 0, 0, true},
            {"a b path:(c || d)", "ab", false, 0, 0, false},
            {"a b path:(c || d)", "acd", false, 0, 0, false},
            {"a nocase:(b || c) d", "abd", false, 0, 0, true},
            {"a nocase:(b || c) d", "ad", false, 0, 0, false},
            {"a !b", "ac", false, 0, 0, true},
            {"a !b", "ab", false, 0, 0, false},
            {"a !b", "cd", false, 0, 0, false},
            {"a b !c", "abc", false, 0, 0, false},
            {"a b !c", "abd", false, 0, 0, true},
            {"a b c !d", "abcd", false, 0, 0, false},
            {"a b c !d", "abce", false, 0, 0, true},
            // Closing bracket without corresponding open bracket
            //{"a)", "a", 0, 0, false},
            {"a !b || c)", "ad", false, 0, 0, false},
            {"a !b || c)", "c", false, 0, 0, false},
            {"a !b || c)", "ac", false, 0, 0, false},
            {"a !b || c)", "ab", false, 0, 0, false},
            {"a !b || c)", "b", false, 0, 0, false},

            // fields
            {"size:1", "test", false, 1, 0, true},
            {"size:300..", "test", false, 1000, 0, true},
            {"size:300..", "test", false, 200, 0, false},
            {"size:>300", "test", false, 301, 0, true},
            {"size:>300", "test", false, 300, 0, false},
            {"size:>=300", "test", false, 300, 0, true},
            {"size:>300 size:<400", "test", false, 350, 0, true},
            {"size:>300 size:<400", "test", false, 250, 0, false},
            {"size:>300 size:<400", "test", false, 450, 0, false},
            {"size:>1MB", "test", false, 1000001, 0, true},
            {"size:>1MB", "test", false, 1000000, 0, false},
            {"size:abc", "test", false, 1000000, 0, false},
            {"size:abc test", "test", false, 1000000, 0, false},
            {"size:abc abc", "test", false, 1000000, 0, false},
            // bug #388
            {"size:1kb..2kb", "test", false, 1000, 0, true},
            {"size:empty", "test", false, 0, 0, true},
            {"size:empty", "test", false, 1, 0, false},
            {"size:tiny", "test", false, 0, 0, false},
            {"size:tiny", "test", false, 10000, 0, true},
            {"size:tiny", "test", false, 10001, 0, false},
            {"size:small", "test", false, 10001, 0, true},
            {"size:=small", "test", false, 10002, 0, true},
            {"size:MEDIUM", "test", false, 500000, 0, true},
            {"size:large", "test", false, 16000000, 0, true},
            {"size:huge", "test", false, 16000001, 0, true},
            {"size:gigantic", "test", false, 200000000, 0, true},
            {"size:gigantic", "test", false, 128000000, 0, false},
            {"size:>small", "test", false, 100000, 0, false},
            {"size:>small", "test", false, 100001, 0, true},
            {"size:>=small", "test", false, 10001, 0, true},
            {"size:<small", "test", false, 10001, 0, false},
            {"size:<=small", "test", false, 100000, 0, true},
            {"size:<=small", "test", false, 100001, 0, false},
            {"size:tiny..medium", "test", false, 1000000, 0, true},
            {"size:tiny..medium", "test", false, 1000001, 0, false},
            {"len:4", "test", false, 0, 0, true},
            {"len:5", "test", false, 0, 0, false},
            {"len:3..4", "test", false, 0, 0, true},
            {"len:5..", "test", false, 0, 0, false},
            {"len:>3", "test", false, 0, 0, true},
            {"len:<4", "test", false, 0, 0, false},
            {"len:5", "größe", false, 0, 0, true},
            {"len:x", "test", false, 0, 0, false},

            {"regex:suffix$", "suffix prefix", false, 0, 0, false},
            {"regex:suffix$", "prefix suffix", false, 0, 0, true},
            {"exact:ABC", "aBc", false, 0, 0, true},
            {"exact:ABC", "aBcd", false, 0, 0, false},
            {"case:exact:ABC", "aBc", false, 0, 0, false},
            {"exact:Ȁ", "Ȁ", false, 0, 0, true},
            {"exact:ȁ", "Ȁ", false, 0, 0, true},
            {"exact:Ȁ", "ȁ", false, 0, 0, true},
            {"case:exact:ȁ", "Ȁ", false, 0, 0, false},
            {"case:exact:Ȁ", "ȁ", false, 0, 0, false},
            {"case:exact:Ȁ", "Ȁ", false, 0, 0, true},
            {"exact:Ȁ", "Ȁb", false, 0, 0, false},
            {"case:(A (b || c)) d", "AbD", false, 0, 0, true},
            {"D case:(A (b || c))", "Acd", false, 0, 0, true},
            {"case:(A (b || c)) d", "ab", false, 0, 0, false},
            {"case:(A (b || c)) d", "AC", false, 0, 0, false},
            {"!case:(A || B) c", "ac", false, 0, 0, true},
            {"!case:(A || B) c", "bc", false, 0, 0, true},
            {"!case:(A || B) c", "abc", false, 0, 0, true},
            {"!case:(A || B) c", "Ac", false, 0, 0, false},
            {"!case:(A || B) c", "Bc", false, 0, 0, false},
            {"!case:(A || B) c", "ABc", false, 0, 0, false},
            {"!case:(A || B) c", "abd", false, 0, 0, false},
            {"ext:pdf;jpg", "test.pdf", false, 0, 0, true},
            {"ext:pdf;jpg", "test.jpg", false, 0, 0, true},
            {"ext:pdf;jpg", "test.c", false, 0, 0, false},
            {"ext:", "test.c", false, 0, 0, false},
            {"ext:", "test", false, 0, 0, true},
            {"case:(TE || AB) cd", "TEcd", false, 0, 0, true},
            {"case:(TE || AB) cd", "ABcd", false, 0, 0, true},
            {"case:(TE || AB) cd", "AB", false, 0, 0, false},
            {"case:(TE || AB) cd", "TE", false, 0, 0, false},
            {"case:(TE || AB) cd", "ABTE", false, 0, 0, false},
            {"case:(TE || AB) cd", "cd", false, 0, 0, false},
            {"nocase:a", "A", false, 0, QUERY_FLAG_MATCH_CASE, true},

            {"depth:0", "/", false, 0, 0, true},
            {"depth:2", "/1/2/3", false, 0, 0, false},
            {"depth:3", "/1/2/3", false, 0, 0, true},

            {"path:d", "/a/b/c", false, 0, 0, false},
            {"path:a", "/a/b/c", false, 0, 0, true},
            {"path:b", "/a/b/c", false, 0, 0, true},
            {"path:c", "/a/b/c", false, 0, 0, true},
            {"path:/", "/a/b/c", false, 0, 0, true},
            {"path:/a/b/c", "/a/b/c", false, 0, 0, true},
            {"path:(a && b && c && d)", "/a/b/c", false, 0, 0, false},
            {"path:(a && b && c)", "/a/b/c", false, 0, 0, true},

            {"parent:/b/a", "/a/b/c", false, 0, 0, false},
            {"parent:/a/b", "/a/b/c", false, 0, 0, true},

            // macros
            {"test || (pic: video:)", "test.jpg", false, 0, 0, true},
            {"test || (pic: video:)", "test.mp4", false, 0, 0, true},
            {"test || (pic: video:)", "test.mp4", false, 0, 0, true},
            {"test || (pic: video:)", "test.doc", false, 0, 0, true},
            {"test || (pic: video:)", "test.doc", false, 0, 0, true},

            // bug reports:
            // #360
            {"(", "test", false, 0, QUERY_FLAG_REGEX, false},
            {"folder:", "", false, 0, 0, false},

        };

        for (uint32_t i = 0; i < G_N_ELEMENTS(main_tests); i++) {
            QueryTest *t = &main_tests[i];
            g_print("main_query: %d\n", i);
            test_query(t);
        }
    }
}

static void
test_position_and_accents(void) {
    if (!set_locale("en_US.UTF-8")) {
        return;
    }
    const FsearchQueryFlags accents = QUERY_FLAG_IGNORE_ACCENTS;
    QueryTest tests[] = {
        // Whole words
        {"ww:car", "my car.txt", false, 0, 0, true},
        {"ww:car", "car", false, 0, 0, true},
        {"ww:car", "my_car_2.txt", false, 0, 0, true},
        {"ww:car", "Car-park", false, 0, 0, true},
        {"ww:car", "cart", false, 0, 0, false},
        {"ww:car", "scar", false, 0, 0, false},
        {"ww:car", "car2", false, 0, 0, false},
        {"ww:car", "caré", false, 0, 0, false},
        {"ww:car", "cart car", false, 0, 0, true},
        {"wholeword:case:car", "Car", false, 0, 0, false},
        {"ww:\"my car\"", "in my car", false, 0, 0, true},
        {"ww:\"my car\"", "in my cart", false, 0, 0, false},
        {"ww:über", "Über uns", false, 0, 0, true},
        {"ww:über", "darüber", false, 0, 0, false},
        // Only the side with a letter or a digit has to be the end of a word
        {"ww:.txt", "car.txt", false, 0, 0, true},
        {"ww:.txt", "car.txt2", false, 0, 0, false},
        {"ww:c?r", "my cur", false, 0, 0, true},
        {"ww:c?r", "my curb", false, 0, 0, false},
        {"ww:regex:c.r", "my cur", false, 0, 0, true},
        {"ww:regex:c.r", "my curb", false, 0, 0, false},
        {"car", "scar", false, 0, QUERY_FLAG_WHOLE_WORD, false},
        {"noww:car", "scar", false, 0, QUERY_FLAG_WHOLE_WORD, true},
        {"", "scar", false, 0, QUERY_FLAG_WHOLE_WORD, true},
        // Special characters aren't part of a regular expression
        {"ww:a+b.c", "a+b.c", false, 0, 0, true},
        {"ww:a+b.c", "aab.c", false, 0, 0, false},

        // Start and end
        {"startwith:my", "My car", false, 0, 0, true},
        {"startswith:car", "my car", false, 0, 0, false},
        {"startwith:m?.c", "my.car", false, 0, 0, true},
        {"startwith:regex:a|b", "bus", false, 0, 0, true},
        {"startwith:regex:a|b", "cab", false, 0, 0, false},
        {"endwith:car", "my CAR", false, 0, 0, true},
        {"endswith:my", "my car", false, 0, 0, false},
        {"endwith:case:car", "my CAR", false, 0, 0, false},
        {"startwith:car endwith:txt", "car.txt", false, 0, 0, true},
        {"startwith:car !endwith:txt", "car.txt", false, 0, 0, false},
        {"startwith:car", "/home/car", false, 0, 0, true},
        {"startwith:/home", "/home/car", false, 0, QUERY_FLAG_AUTO_SEARCH_IN_PATH, true},
        {"startwith:home", "/home/car", false, 0, QUERY_FLAG_SEARCH_IN_PATH, false},

        // Accents. "e\u0301" is e and the accent as two characters.
        {"creme brulee", "Crème Brûlée", false, 0, 0, false},
        {"creme brulee", "Crème Brûlée", false, 0, accents, true},
        {"noaccents:creme", "Crème", false, 0, 0, true},
        {"accents:creme", "Crème", false, 0, accents, false},
        {"nodiacritics:crème", "Creme", false, 0, 0, true},
        {"cafe\u0301", "CAFÉ", false, 0, accents, true},
        {"café", "cafe\u0301", false, 0, accents, true},
        {"case:cafe", "Café", false, 0, accents, false},
        {"case:Cafe", "Café", false, 0, accents, true},
        {"exact:cafe", "Café", false, 0, accents, true},
        {"exact:cafe", "Cafés", false, 0, accents, false},
        {"caf?", "Café", false, 0, accents, true},
        {"regex:^cafe$", "Café", false, 0, accents, true},
        {"ww:cafe", "le Café", false, 0, accents, true},
        {"ww:caf", "le Café", false, 0, accents, false},
        {"lodz", "Łódź", false, 0, accents, true},
        {"orsted", "Ørsted", false, 0, accents, true},
        {"/musee/", "/Musée/plan", false, 0, accents | QUERY_FLAG_AUTO_SEARCH_IN_PATH, true},
        {"елка", "ЁЛКА", false, 0, accents, true},
        {"exact:елка", "ёлка", false, 0, accents, true},
        // These are different letters, not accents
        {"か", "が", false, 0, accents, false},
        {"한", "한국", false, 0, accents, true},
        {"ᄒ", "한국", false, 0, accents, false},
        // File names don't have to be valid UTF-8
        {"cafe", "\xff café", false, 0, accents, true},
        {"ww:cafe", "\xff cafe", false, 0, 0, true},
        {"regex:c.*e$", "\xff cafe", false, 0, 0, true},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); i++) {
        test_query(&tests[i]);
    }
}

static void
test_turkic_case_mapping(void) {
    if (set_locale("tr_TR.UTF-8")) {
        QueryTest tr_tests[] = {
            // Mismatches
            {"i", "ı", false, 0, false},
            {"i", "I", false, 0, false},
            {"ı", "i", false, 0, false},
            {"ı", "İ", false, 0, false},
            {"İ", "ı", false, 0, false},
            {"İ", "I", false, 0, false},
            {"I", "i", false, 0, false},
            {"I", "İ", false, 0, false},

            // Matches
            {"ı", "I", false, 0, true},
            {"i", "İ", false, 0, true},
            // trigger 0, wildcard search
            //{"ı*", "I", 0, true},
            //{"i*", "İ", 0, true},
            //{"I*", "ı", 0, true},
            //{"İ*", "i", 0, true},
        };

        for (uint32_t i = 0; i < G_N_ELEMENTS(tr_tests); i++) {
            QueryTest *t = &tr_tests[i];
            test_query(t);
            // the tests still need to pass if haystack and needle are swapped, since they're all single characters
            test_query(t);
        }
    }
}

static void
test_german_case_mapping(void) {
    if (set_locale("de_DE.UTF-8")) {
        QueryTest de_tests[] = {
            // Mismatches
            {"a", "ä", false, 0, 0, false},
            {"A", "ä", false, 0, 0, false},
            {"a", "Ä", false, 0, 0, false},
            {"A", "Ä", false, 0, 0, false},
            {"o", "ö", false, 0, 0, false},
            {"O", "ö", false, 0, 0, false},
            {"o", "Ö", false, 0, 0, false},
            {"O", "Ö", false, 0, 0, false},
            {"u", "ü", false, 0, 0, false},
            {"U", "ü", false, 0, 0, false},
            {"u", "Ü", false, 0, 0, false},
            {"U", "Ü", false, 0, 0, false},

            // Matches
            {"ä", "ä", false, 0, 0, true},
            {"ö", "ö", false, 0, 0, true},
            {"ü", "ü", false, 0, 0, true},
            {"Ä", "ä", false, 0, 0, true},
            {"Ö", "ö", false, 0, 0, true},
            {"Ü", "ü", false, 0, 0, true},

            {"ß", "ẞ", false, 0, 0, true},
        };

        for (uint32_t i = 0; i < G_N_ELEMENTS(de_tests); i++) {
            QueryTest *t = &de_tests[i];
            test_query(t);
            // the tests still need to pass if haystack and needle are swapped, since they're all single characters
            test_query(t);
        }
    }
}

static bool
matches(FsearchDatabaseEntry *entry, const char *search_term) {
    g_autoptr(FsearchQuery) query = fsearch_query_new(search_term, NULL, NULL, 0, "debug_query");
    FsearchQueryMatchData *match_data = fsearch_query_match_data_new(NULL, NULL);
    fsearch_query_match_data_set_entry(match_data, entry);
    const bool found = fsearch_query_match(query, match_data);
    fsearch_query_match_data_free(match_data);
    return found;
}

static void
test_metadata(void) {
    FsearchDatabaseEntry *entry = db_entry_new(DATABASE_INDEX_PROPERTY_FLAG_DEFAULT | DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL,
                                               ".profile",
                                               NULL,
                                               DATABASE_ENTRY_TYPE_FILE);
    // In the middle of 2001 and 2011, so that the time zone doesn't matter
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_CREATION_TIME, 1000000000);
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_ACCESS_TIME, 1310000000);
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_OWNER, 0);
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_PERMISSIONS, 0640);

    const struct {
        const char *search_term;
        bool result;
    } tests[] = {
        {"dc:2001", true},
        {"datecreated:2001", true},
        {"dc:2011", false},
        {"dc:2000..2002", true},
        {"dc:..2000", false},
        {"da:2011", true},
        {"dateaccessed:<2002", false},
        {"da:>2002", true},
        {"da:nonsense", false},
        {"owner:root", true},
        {"owner:0", true},
        {"owner:4000000000", false},
        {"owner:no-such-user;root", true},
        {"owner:no-such-user;root;4000000000 profile", true},
        {"owner:no-such-user", false},
        {"!owner:no-such-user;4000000000", true},
        {"owner:-1", false},
        {"perm:640", true},
        {"perm:0640", true},
        {"perm:64", false},
        {"perm:-600", true},
        {"perm:-644", false},
        {"perm:/044", true},
        {"perm:/111", false},
        {"perm:rw", false},
        {"perm:9", false},
        {"perm:77777", false},
        {"hidden:", true},
        {"!hidden:", false},
        {"hidden: other", false},
        {"file:hidden: perm:640 dc:2001 owner:root", true},
        {"folder:hidden:", false},
    };
    for (uint32_t i = 0; i < G_N_ELEMENTS(tests); ++i) {
        if (matches(entry, tests[i].search_term) != tests[i].result) {
            g_error("wrong result for \"%s\"", tests[i].search_term);
        }
    }

    // File systems which don't store the creation date
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_CREATION_TIME, 0);
    g_assert_false(matches(entry, "dc:..2020"));
    g_assert_false(matches(entry, "dc:<2020"));
    db_entry_free(entry);

    // Properties which aren't indexed
    entry = db_entry_new(DATABASE_INDEX_PROPERTY_FLAG_DEFAULT, "visible.txt", NULL, DATABASE_ENTRY_TYPE_FILE);
    const char *not_indexed[] = {"dc:<2020", "da:<2020", "owner:root", "perm:/0", "perm:0", "hidden:"};
    for (uint32_t i = 0; i < G_N_ELEMENTS(not_indexed); ++i) {
        g_assert_false(matches(entry, not_indexed[i]));
    }
    db_entry_free(entry);
}

int
main(int argc, char *argv[]) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/query/main", test_main);
    g_test_add_func("/FSearch/query/position_and_accents", test_position_and_accents);
    g_test_add_func("/FSearch/query/mappings_turkic", test_turkic_case_mapping);
    g_test_add_func("/FSearch/query/mappings_german", test_german_case_mapping);
    g_test_add_func("/FSearch/query/metadata", test_metadata);
    return g_test_run();
}