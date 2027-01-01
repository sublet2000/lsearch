#include "fsearch_advanced_search.h"
#include "fsearch_bookmarks.h"
#include "fsearch_navigation.h"

#include <stdint.h>
#include <stdlib.h>

static void
test_build(void) {
    g_autoptr(GString) query = g_string_new(NULL);
    fsearch_advanced_search_add(query, " a ext:c ");
    fsearch_advanced_search_add_phrase(query, "say \"hi\"");
    fsearch_advanced_search_add_any(query, "x  \"y z\" \"w");
    fsearch_advanced_search_add_none(query, "n m");
    g_assert_cmpstr(query->str, ==, "a ext:c \"say \"\\\"\"hi\"\\\"\"\" (x | \"y z\" | \"w\") !n !m");

    // Nothing to add
    fsearch_advanced_search_add(query, NULL);
    g_string_truncate(query, 0);
    fsearch_advanced_search_add(query, " ");
    fsearch_advanced_search_add_phrase(query, "");
    fsearch_advanced_search_add_any(query, "");
    fsearch_advanced_search_add_none(query, NULL);
    fsearch_advanced_search_add_function(query, "ext:", " ");
    fsearch_advanced_search_add_range(query, "size:", "", " ", "kb");
    fsearch_advanced_search_add_folder(query, "", TRUE);
    g_assert_cmpstr(query->str, ==, "");
}

static void
test_functions(void) {
    g_autoptr(GString) query = g_string_new(NULL);
    fsearch_advanced_search_add_function(query, "ext:", "jpg;png");
    fsearch_advanced_search_add_function(query, "content:", "two words");
    fsearch_advanced_search_add_range(query, "size:", "1", "2.5", "mb");
    fsearch_advanced_search_add_range(query, "size:", "10gb", NULL, "mb");
    fsearch_advanced_search_add_range(query, "dm:", NULL, "today", NULL);
    g_assert_cmpstr(query->str, ==, "ext:jpg;png content:\"two words\" size:1mb..2.5mb size:>=10gb dm:<=today");

    g_string_truncate(query, 0);
    fsearch_advanced_search_add_folder(query, "/home/a b/", TRUE);
    fsearch_advanced_search_add_folder(query, "/home/", FALSE);
    fsearch_advanced_search_add_folder(query, "/", FALSE);
    fsearch_advanced_search_add_folder(query, "src", TRUE);
    g_assert_cmpstr(query->str, ==, "startwith:path:\"/home/a b/\" parent:/home parent:/ path:src/");
}

static void
visit(FsearchNavigation *navigation, const char *query) {
    g_autoptr(FsearchBookmark) search = fsearch_bookmark_new(NULL, query);
    fsearch_navigation_visit(navigation, search);
}

static void
test_navigation(void) {
    FsearchNavigation *navigation = fsearch_navigation_new();
    g_assert_null(fsearch_navigation_go(navigation, -1));
    visit(navigation, "");
    visit(navigation, "a");
    visit(navigation, "a");
    visit(navigation, "b");
    g_assert_null(fsearch_navigation_go(navigation, 1));
    g_assert_cmpstr(fsearch_navigation_go(navigation, -1)->query, ==, "a");
    visit(navigation, "a");
    g_assert_cmpstr(fsearch_navigation_go(navigation, 1)->query, ==, "b");
    g_assert_cmpstr(fsearch_navigation_go(navigation, -1)->query, ==, "a");
    visit(navigation, "c");
    g_assert_null(fsearch_navigation_go(navigation, 1));
    g_assert_cmpstr(fsearch_navigation_go(navigation, -1)->query, ==, "a");
    g_assert_cmpstr(fsearch_navigation_go(navigation, -1)->query, ==, "");
    g_assert_null(fsearch_navigation_go(navigation, -1));
    fsearch_navigation_free(navigation);

    // The oldest ones are dropped
    navigation = fsearch_navigation_new();
    for (uint32_t i = 0; i < 500; ++i) {
        g_autofree char *query = g_strdup_printf("%u", i);
        visit(navigation, query);
    }
    g_assert_cmpstr(fsearch_navigation_go(navigation, -1)->query, ==, "498");
    while (fsearch_navigation_can_go(navigation, -1)) {
        fsearch_navigation_go(navigation, -1);
    }
    g_assert_cmpint(atoi(fsearch_navigation_go(navigation, 1)->query), >, 200);
    fsearch_navigation_free(navigation);
}

int
main(int argc, char **argv) {
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/FSearch/advanced_search/build", test_build);
    g_test_add_func("/FSearch/advanced_search/functions", test_functions);
    g_test_add_func("/FSearch/advanced_search/navigation", test_navigation);
    return g_test_run();
}
