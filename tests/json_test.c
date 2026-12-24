// The JSON parser: numbers of any length, and what it must refuse.

#include "../src/rextty.c"
#include "frontend_none.c"

static void expect_num(const char *text, f64 want)
{
    Json *j = json_parse(text, strlen(text));
    f64 got = j ? json_get_num(j, "n", NAN) : NAN;
    if (!j || !(got == want || (isinf(want) && isinf(got)) || fabs(got - want) <= fabs(want) * 1e-12))
    {
        printf("FAIL %s: got %g, want %g\n", text, got, want);
        failures++;
    }
    json_free(j);
}

static void expect_bad(const char *text)
{
    Json *j = json_parse(text, strlen(text));
    if (j)
    {
        printf("FAIL %s: parsed, should fail\n", text);
        failures++;
    }
    json_free(j);
}

static void expect_number_text(const char *text, bool want)
{
    if (json_is_number(text) != want)
    {
        printf("FAIL json_is_number(%s): want %s\n", text, want ? "true" : "false");
        failures++;
    }
}

// a big message of tiny values doesn't take gigabytes
static void expect_bounded(void)
{
    u64 size = 2 * (u64)MAX_JSON_VALUES + 3;
    char *text = malloc(size + 1);
    memset(text, '0', size);
    text[0] = '[', text[size - 1] = ']', text[size] = 0;
    for (u64 i = 2; i < size - 1; i += 2)
    {
        text[i] = ',';
    }
    Json *j = json_parse(text, size);
    CHECK("millions of values are refused", !j);
    json_free(j);
    free(text);
}

static void expect_quoted(const char *text, const char *expected)
{
    Buffer b = {0};
    json_quote_str(&b, text);
    CHECK("a quoted text", b.len == strlen(expected) && !memcmp(b.p, expected, b.len));
    buffer_free(&b);
}

s32 main(void)
{
    expect_bounded();
    // action arguments: a JSON number goes in as one, anything else is quoted
    const char *numbers[] = {"0", "-0", "42", "-1.5e3", "1E+9", "0.25"};
    const char *not_numbers[] = {"", "-", "inf", "nan", "Infinity", "0x10", "+5", ".5", "1.", "01", "1e", "1e+", "1 "};
    for (u64 i = 0; i < array_count(numbers); i++)
    {
        expect_number_text(numbers[i], true);
    }
    for (u64 i = 0; i < array_count(not_numbers); i++)
    {
        expect_number_text(not_numbers[i], false);
    }
    expect_num("{\"n\":42}", 42);
    expect_num("{\"n\":-1.5e3}", -1500);
    // longer than the 63 characters it used to stop at
    expect_num("{\"n\":12345678901234567890123456789012345678901234567890123456789012345678901234567890}",
               1.2345678901234567890e79);
    expect_num("{\"n\":0.000000000000000000000000000000000000000000000000000000000000000000000000000001}", 1e-78);
    expect_num("{\"n\":1e400}", INFINITY);
    expect_bad("{\"n\":-}");
    expect_bad("{\"n\":}");
    // Rex ends a connection that sends bytes that aren't UTF-8
    expect_quoted("caf\xc3\xa9 \xf0\x9f\x91\x8d", "\"caf\xc3\xa9 \xf0\x9f\x91\x8d\"");
    expect_quoted("caf\xe9 x", "\"caf\xef\xbf\xbd x\"");
    expect_quoted("\xe9", "\"\xef\xbf\xbd\"");
    expect_quoted("a\xe2\x82", "\"a\xef\xbf\xbd\xef\xbf\xbd\"");
    expect_quoted("\xed\xa0\x80\"\n", "\"\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd\\\"\\n\"");
    if (!failures)
    {
        printf("json: all passed\n");
    }
    return failures != 0;
}
