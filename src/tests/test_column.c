#include "fsearch_column.h"

#include <glib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void
assert_order(const char *order, const char *expected) {
    g_autoptr(GPtrArray) columns = fsearch_column_get_all(order);
    g_autoptr(GString) ids = g_string_new(NULL);
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column = g_ptr_array_index(columns, i);
        g_string_append_printf(ids, "%s%s", i > 0 ? "," : "", column->id);
    }
    g_assert_cmpstr(ids->str, ==, expected);
}

static void
test_order(void) {
    const char *default_order = "name,path,extension,type,size,modified,created,accessed,owner,permissions,runs,last-run";
    assert_order(NULL, default_order);
    assert_order("", default_order);
    // Configs might be edited by hand, or written by a newer or older version
    assert_order("size, name,unknown,size,,permissions",
                 "size,name,permissions,path,extension,type,modified,created,accessed,owner,runs,last-run");
}

static void
test_config(void) {
    FsearchConfig *config = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load_default(config));

    // Every column needs its own place in the config
    g_autoptr(GPtrArray) columns = fsearch_column_get_all(NULL);
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column = g_ptr_array_index(columns, i);
        g_assert_true(fsearch_column_get_for_property(column->property) == column);
        g_assert_true(fsearch_column_get_for_id(column->id) == column);
        g_assert_true(fsearch_column_get_for_sort_name(column->sort_name) == column);
        // The defaults of the config and the columns are the same
        g_assert_cmpint(fsearch_column_get_visible(column, config), ==, column->visible_by_default);
        g_assert_cmpint(fsearch_column_get_width(column, config), ==, column->default_width);

        fsearch_column_set_visible(column, config, i % 2);
        fsearch_column_set_width(column, config, 1000 + i);
    }
    config->column_order = g_strdup("size,name");
    g_assert_true(config_make_dir());
    g_assert_true(config_save(config));
    config_free(config);

    config = calloc(1, sizeof(FsearchConfig));
    g_assert_true(config_load(config));
    for (uint32_t i = 0; i < columns->len; ++i) {
        const FsearchColumn *column = g_ptr_array_index(columns, i);
        // The name is always visible
        g_assert_cmpint(fsearch_column_get_visible(column, config), ==, i % 2 || i == 0);
        g_assert_cmpint(fsearch_column_get_width(column, config), ==, 1000 + i);
    }
    g_assert_cmpstr(config->column_order, ==, "size,name");
    config_free(config);
}

static void
test_available(void) {
    const FsearchColumn *size = fsearch_column_get_for_property(DATABASE_INDEX_PROPERTY_SIZE);
    const FsearchColumn *type = fsearch_column_get_for_property(DATABASE_INDEX_PROPERTY_FILETYPE);
    const FsearchColumn *owner = fsearch_column_get_for_property(DATABASE_INDEX_PROPERTY_OWNER);
    g_assert_true(fsearch_column_is_available(size, DATABASE_INDEX_PROPERTY_FLAG_DEFAULT));
    g_assert_true(fsearch_column_is_available(type, DATABASE_INDEX_PROPERTY_FLAG_DEFAULT));
    g_assert_false(fsearch_column_is_available(owner, DATABASE_INDEX_PROPERTY_FLAG_DEFAULT));
    g_assert_true(fsearch_column_is_available(owner,
                                              DATABASE_INDEX_PROPERTY_FLAG_DEFAULT | DATABASE_INDEX_PROPERTY_FLAG_OWNER));
}

static void
assert_text(FsearchDatabaseEntry *entry, FsearchDatabaseIndexProperty property, const char *expected) {
    g_autoptr(FsearchDatabaseEntryInfo)
        info = fsearch_database_entry_info_new(entry, NULL, 0, false, FSEARCH_DATABASE_ENTRY_INFO_FLAG_ALL
                                                                          & ~FSEARCH_DATABASE_ENTRY_INFO_FLAG_HIGHLIGHTS);
    g_autofree char *text = fsearch_column_get_text(property, info, FSEARCH_SIZE_FORMAT_DECIMAL, NULL);
    g_assert_cmpstr(text, ==, expected);
}

static void
assert_permissions(FsearchDatabaseEntry *entry, int64_t mode, const char *expected) {
    g_assert_true(db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_PERMISSIONS, mode));
    assert_text(entry, DATABASE_INDEX_PROPERTY_PERMISSIONS, expected);
}

static void
test_text(void) {
    FsearchDatabaseEntry *entry = db_entry_new(DATABASE_INDEX_PROPERTY_FLAG_DEFAULT | DATABASE_INDEX_PROPERTY_FLAG_OPTIONAL,
                                               "file.txt",
                                               NULL,
                                               DATABASE_ENTRY_TYPE_FILE);
    db_entry_set_mtime(entry, 1000000000);
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_CREATION_TIME, 0);
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_ACCESS_TIME, 0);

    assert_text(entry, DATABASE_INDEX_PROPERTY_NAME, "file.txt");
    assert_text(entry, DATABASE_INDEX_PROPERTY_EXTENSION, "txt");
    assert_text(entry, DATABASE_INDEX_PROPERTY_MODIFICATION_TIME, "2001-09-09 01:46");
    assert_text(entry, DATABASE_INDEX_PROPERTY_ACCESS_TIME, "1970-01-01 00:00");
    // Not every file system stores it
    assert_text(entry, DATABASE_INDEX_PROPERTY_CREATION_TIME, "");

    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_OWNER, 0);
    assert_text(entry, DATABASE_INDEX_PROPERTY_OWNER, "root");
    // Nobody has this ID
    db_entry_set_number(entry, DATABASE_INDEX_PROPERTY_OWNER, 4000000123);
    assert_text(entry, DATABASE_INDEX_PROPERTY_OWNER, "4000000123");

    assert_permissions(entry, 0644, "rw-r--r--");
    assert_permissions(entry, 0, "---------");
    assert_permissions(entry, 04755, "rwsr-xr-x");
    assert_permissions(entry, 02640, "rw-r-S---");
    assert_permissions(entry, 01777, "rwxrwxrwt");
    db_entry_free(entry);

    entry = db_entry_new(DATABASE_INDEX_PROPERTY_FLAG_DEFAULT, "file.txt", NULL, DATABASE_ENTRY_TYPE_FILE);
    assert_text(entry, DATABASE_INDEX_PROPERTY_CREATION_TIME, "");
    assert_text(entry, DATABASE_INDEX_PROPERTY_ACCESS_TIME, "");
    assert_text(entry, DATABASE_INDEX_PROPERTY_OWNER, "");
    assert_text(entry, DATABASE_INDEX_PROPERTY_PERMISSIONS, "");
    db_entry_free(entry);
}

static void
assert_time(const char *format, const char *expected) {
    g_autofree char *text = fsearch_column_format_time(1000000000, format);
    g_assert_cmpstr(text, ==, expected);
}

static void
test_format_time(void) {
    g_setenv("TZ", "UTC", TRUE);
    tzset();
    assert_time(NULL, "2001-09-09 01:46");
    assert_time("", "2001-09-09 01:46");
    assert_time("%d.%m.%y", "09.09.01");
    assert_time("no code", "no code");
    // Too long
    g_autofree char *format = g_strnfill(1000, 'a');
    assert_time(format, "");
}

int
main(int argc, char **argv) {
    // Keeps the config of the user out of the test
    g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
    g_setenv("TZ", "UTC", TRUE);
    g_test_add_func("/FSearch/column/order", test_order);
    g_test_add_func("/FSearch/column/config", test_config);
    g_test_add_func("/FSearch/column/available", test_available);
    g_test_add_func("/FSearch/column/text", test_text);
    g_test_add_func("/FSearch/column/format_time", test_format_time);
    return g_test_run();
}
