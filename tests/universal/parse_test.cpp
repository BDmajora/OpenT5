// Edge case tests for the shared text parser: tokens, comments, strings, numbers, CSV, sessions and marks.
#include <universal/q_parse.h>
#include <qcommon/common.h>

#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

// Number of failed checks.
static int g_failures;
// Number of checks run.
static int g_checks;

#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            ++g_failures;                                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                            \
    } while (0)

extern ParseThreadInfo g_parse[4];

// Number of Com_Error calls.
static int g_errors;
// Text of the last error or print.
static std::string g_lastMessage;
// Number of Com_PrintError calls.
static int g_printErrors;
// Number of Com_PrintWarning calls.
static int g_warnings;
// Number of Com_Printf calls.
static int g_prints;
// Thread kind the stub thread queries report.
static int g_threadKind;
// Value the assertion handler returns.
static bool g_assertResult = true;
// Number of debug traps raised after refused assertions.
static volatile sig_atomic_t g_traps;

// Formats the message into the last message text.
static void Record(const char *fmt, va_list args)
{
    char text[8192];
    std::vsnprintf(text, sizeof(text), fmt, args);
    g_lastMessage = text;
}

// Counts the error and records its text.
void Com_Error(errorParm_t, const char *fmt, ...)
{
    ++g_errors;
    va_list args;
    va_start(args, fmt);
    Record(fmt, args);
    va_end(args);
}

// Counts the print and records its text.
void Com_PrintError(int, const char *fmt, ...)
{
    ++g_printErrors;
    va_list args;
    va_start(args, fmt);
    Record(fmt, args);
    va_end(args);
}

// Counts the warning and records its text.
void Com_PrintWarning(int, const char *fmt, ...)
{
    ++g_warnings;
    va_list args;
    va_start(args, fmt);
    Record(fmt, args);
    va_end(args);
}

// Counts the print.
void Com_Printf(int, const char *, ...)
{
    ++g_prints;
}

// Returns the configured result.
bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    return g_assertResult;
}

// Counts a debug trap and resumes after it.
static void CountTrap(int)
{
    ++g_traps;
}

// Reports the main thread when the stub kind is zero.
bool Sys_IsMainThread()
{
    return g_threadKind == 0;
}

// Reports the render thread when the stub kind is one.
bool Sys_IsRenderThread()
{
    return g_threadKind == 1;
}

// Reports the server thread when the stub kind is two.
bool Sys_IsServerThread()
{
    return g_threadKind == 2;
}

// Reports the database thread when the stub kind is three.
bool Sys_IsDatabaseThread()
{
    return g_threadKind == 3;
}

// Appends src to dest within size bytes.
void I_strncat(char *dest, int size, const char *src)
{
    const size_t used = std::strlen(dest);
    std::snprintf(dest + used, size - used, "%s", src);
}

// Returns the next token text.
static std::string Next(const char **text)
{
    return Com_Parse(text)->token;
}

// Returns the next token text on the current line.
static std::string NextOnLine(const char **text)
{
    return Com_ParseOnLine(text)->token;
}

// Checks tokens, comments, line counts and punctuation in the default space delimited mode.
static void TestSpaceDelimited()
{
    Com_InitParse();
    Com_BeginParseSession("space.cfg");
    const char *text = "set  name value // comment\n/* block\ncomment */ bind \"two words\" \xFF" "hash\xE9" "end";
    CHECK(Next(&text) == "set" && Com_GetTokenType() == PARSE_TOKEN_UNKNOWN && Com_GetCurrentParseLine() == 1);
    CHECK(Next(&text) == "name" && Next(&text) == "value");
    CHECK(Next(&text) == "bind" && Com_GetCurrentParseLine() == 3);
    CHECK(Next(&text) == "two words" && Com_GetTokenType() == PARSE_TOKEN_STRING);
    CHECK(Next(&text) == "hash" && Next(&text) == "end" && Next(&text) == "" && text == nullptr);
    CHECK(Next(&text) == "" && text == nullptr);

    const char *unterminatedComment = "/* never ends";
    CHECK(Next(&unterminatedComment) == "" && unterminatedComment == nullptr);
    const char *lineComment = "// only";
    CHECK(Next(&lineComment) == "" && lineComment == nullptr);
    const char *empty = "";
    CHECK(Next(&empty) == "" && empty == nullptr);
    const char *spaces = " \t\r\n ";
    CHECK(Next(&spaces) == "" && spaces == nullptr);

    std::string longWord(1500, 'w');
    const char *longText = longWord.c_str();
    CHECK(Next(&longText).size() == 1023 && *longText == 0);
    std::string longString = "\"" + std::string(1500, 's') + "\" after";
    const char *longQuoted = longString.c_str();
    CHECK(Next(&longQuoted).size() == 1023 && Next(&longQuoted) == "after");

    const char *escapes = "\"a\\\"b\\\\c\\n\"";
    CHECK(Next(&escapes) == "a\"b\\c\\n");
    const char *unterminated = "\"open string";
    CHECK(Next(&unterminated) == "open string" && *unterminated == 0 && Next(&unterminated) == "" && unterminated == nullptr);
    const char *multiline = "\"line\none\" next";
    const int before = Com_GetCurrentParseLine();
    CHECK(Next(&multiline) == "line\none" && Com_GetCurrentParseLine() == before + 1 && Next(&multiline) == "next");

    Com_SetKeepStringQuotes(1);
    const char *quoted = "\"kept\"";
    CHECK(Next(&quoted) == "\"kept\"");
    std::string fullQuoted = "\"" + std::string(1100, 'q') + "\"";
    const char *full = fullQuoted.c_str();
    const std::string fullToken = Next(&full);
    CHECK(fullToken.size() == 1023 && fullToken[0] == '"' && fullToken.back() == 'q');
    Com_SetKeepStringQuotes(0);
    Com_EndParseSession();
}

// Checks names, numbers and punctuation when spaces do not delimit tokens.
static void TestPunctuated()
{
    Com_BeginParseSession("code.gsc");
    Com_SetSpaceDelimited(0);
    const char *text = "x+=1.5e-3;y<=-2 z>=.5 a&&b||c!=d==e<<f>>g++h--i*=j/=k&=l|=m-=n @ 3E+2 7e5 9.";
    const char *expected[] = { "x", "+=", "1.5e-3", ";", "y", "<=", "-", "2", "z", ">=", ".5", "a", "&&", "b", "||", "c", "!=",
                               "d", "==", "e", "<<", "f", ">>", "g", "++", "h", "--", "i", "*=", "j", "k", "&=", "l", "|=",
                               "m", "-=", "n", "@", "3E+2", "7e5", "9." };
    text = "x+=1.5e-3;y<=-2 z>=.5 a&&b||c!=d==e<<f>>g++h--i*=j k&=l|=m-=n @ 3E+2 7e5 9.";
    bool all = true;
    for (const char *token : expected)
    {
        const std::string got = Next(&text);
        if (got != token)
        {
            std::fprintf(stderr, "  token %s got %s\n", token, got.c_str());
            all = false;
        }
    }
    CHECK(all && Next(&text) == "");
    const char *types = "name 12 \"s\" ;";
    Next(&types);
    CHECK(Com_GetTokenType() == PARSE_TOKEN_NAME);
    Next(&types);
    CHECK(Com_GetTokenType() == PARSE_TOKEN_NUMBER);
    Next(&types);
    CHECK(Com_GetTokenType() == PARSE_TOKEN_STRING);
    Next(&types);
    CHECK(Com_GetTokenType() == PARSE_TOKEN_PUNCTUATION);
    Com_SetParseNegativeNumbers(1);
    const char *negative = "-7 - 8 path/to\\file _under9";
    CHECK(Next(&negative) == "-7" && Next(&negative) == "-" && Next(&negative) == "8");
    CHECK(Next(&negative) == "path" && Next(&negative) == "/to" && Next(&negative) == "\\file" && Next(&negative) == "_under9");
    const char *slashes = "/= a";
    CHECK(Next(&slashes) == "/" && Next(&slashes) == "=" && Next(&slashes) == "a");
    std::string longNumber(1200, '7');
    const char *number = longNumber.c_str();
    CHECK(Next(&number).size() == 1023);
    std::string longName(1200, 'n');
    const char *name = longName.c_str();
    CHECK(Next(&name).size() == 1023);
    std::string exponent = std::string(1022, '1') + "e+55";
    const char *exp = exponent.c_str();
    CHECK(Next(&exp).size() == 1023);
    std::string exponentSign = std::string(1023, '1') + "e-5";
    const char *exps = exponentSign.c_str();
    CHECK(Next(&exps).size() == 1023);
    Com_SetParseNegativeNumbers(0);
    Com_EndParseSession();
}

// Checks line limited parsing, rest of line, argument counts and unget.
static void TestLines()
{
    Com_BeginParseSession("lines.cfg");
    const char *text = "one two three\nfour five\n";
    CHECK(NextOnLine(&text) == "one" && NextOnLine(&text) == "two");
    Com_UngetToken();
    CHECK(Com_GetLastTokenPos() != nullptr);
    CHECK(NextOnLine(&text) == "two" && NextOnLine(&text) == "three" && NextOnLine(&text) == "");
    CHECK(Com_GetArgCountOnLine(&text) == 0);
    Com_SkipRestOfLine(&text);
    CHECK(Com_GetArgCountOnLine(&text) == 2 && NextOnLine(&text) == "four");
    Com_UngetToken();
    CHECK(Next(&text) == "four");
    CHECK(std::string(Com_ParseRestOfLine(&text)) == "five");
    const int errors = g_errors;
    Com_UngetToken();
    Com_UngetToken();
    CHECK(g_errors == errors + 1);
    Next(&text);
    const char *none = nullptr;
    Com_SkipRestOfLine(&none);
    CHECK(none == nullptr);
    const char *last = "tail";
    Com_SkipRestOfLine(&last);
    CHECK(*last == 0);
    const char *numbers = "2.5 -3 ( 1 2 3 ) 4.25\n";
    CHECK(Com_ParseFloat(&numbers) == 2.5 && Com_ParseInt(&numbers) == -3);
    float m[3] = {};
    Com_Parse1DMatrix(&numbers, 3, m);
    CHECK(m[0] == 1.0f && m[1] == 2.0f && m[2] == 3.0f && Com_ParseFloatOnLine(&numbers) == 4.25);
    const char *rest = "a b c\n";
    std::string line = Com_ParseRestOfLine(&rest);
    CHECK(line == "a b c");
    std::string many;
    for (int i = 0; i < 400; ++i)
        many += "word ";
    const char *longLine = many.c_str();
    CHECK(std::strlen(Com_ParseRestOfLine(&longLine)) == 1023);

    Com_SetSpaceDelimited(0);
    const char *punct = "a b";
    CHECK(NextOnLine(&punct) == "a");
    Com_UngetToken();
    CHECK(NextOnLine(&punct) == "a");
    Com_SetSpaceDelimited(1);
    Com_EndParseSession();
}

// Checks marks, matching, braced sections and comment stripping.
static void TestMarksAndSections()
{
    Com_BeginParseSession("marks.cfg");
    const char *text = "alpha\nbeta gamma";
    com_parse_mark_t mark;
    Com_ParseSetMark(&text, &mark);
    CHECK(Next(&text) == "alpha" && Next(&text) == "beta" && Com_GetCurrentParseLine() == 2);
    Com_ParseReturnToMark(&text, &mark);
    CHECK(Com_GetCurrentParseLine() == 1 && Next(&text) == "alpha");

    const char *match = "( )";
    CHECK(Com_MatchToken(&match, "(", 0) == 1);
    int errors = g_errors;
    const int printErrors = g_printErrors;
    CHECK(Com_MatchToken(&match, "(", 1) == 0 && g_printErrors == printErrors + 1);
    match = "x";
    CHECK(Com_MatchToken(&match, "(", 0) == 0 && g_errors == errors + 1);

    const char *braces = "{ a { b } c } after";
    Next(&braces);
    CHECK(Com_SkipBracedSection(&braces, 1, 8) == 0 && Next(&braces) == "after");
    const char *deep = "{ { { } } } tail";
    CHECK(Com_SkipBracedSection(&deep, 0, 1) == 1 && Next(&deep) == "}");
    const char *unclosed = "{ never";
    CHECK(Com_SkipBracedSection(&unclosed, 0, 8) == 0 && unclosed == nullptr);
    const char *words = "{ ab } x";
    CHECK(Com_SkipBracedSection(&words, 0, 8) == 0 && Next(&words) == "x");

    char source[] = "a // line\r\nb /* block\nmore */ c /* open";
    CHECK(Com_Compress(source) == 9 && !std::strcmp(source, "a \nb \n c "));
    char returns[] = "x\r\ny";
    CHECK(Com_Compress(returns) == 4 && !std::strcmp(returns, "x\r\ny"));
    char plain[] = "";
    CHECK(Com_Compress(plain) == 0 && plain[0] == 0);
    CHECK(Com_Compress(nullptr) == 0);
    Com_EndParseSession();
}

// Checks comma separated values, quotes, empty cells and line breaks.
static void TestCsv()
{
    Com_BeginParseSession("table.csv");
    Com_SetCSV(1);
    const char *text = "a,\"b,c\",\"say \"\"hi\"\"\",\r\n\nlast,\"open";
    CHECK(Next(&text) == "a" && Next(&text) == "b,c" && Next(&text) == "say \"hi\"" && Next(&text) == "last");
    CHECK(Next(&text) == "open" && text && *text == 0 && Next(&text) == "" && text == nullptr);
    const char *carriage = "r\rs,t";
    CHECK(Next(&carriage) == "rs" && Next(&carriage) == "t");
    const char *trailing = "p,\nq";
    CHECK(NextOnLine(&trailing) == "p" && NextOnLine(&trailing) == "" && Next(&trailing) == "q");
    const char *line = "x,y\nz";
    CHECK(NextOnLine(&line) == "x" && NextOnLine(&line) == "y" && NextOnLine(&line) == "" && *line == '\n');
    CHECK(Next(&line) == "z" && line && *line == 0 && Next(&line) == "" && line == nullptr);
    const char *emptyCsv = "";
    CHECK(Next(&emptyCsv) == "" && emptyCsv == nullptr);
    std::string longCell(1500, 'c');
    const char *longCsv = longCell.c_str();
    CHECK(Next(&longCsv).size() == 1023);
    std::string longQuote = "\"" + std::string(1500, 'q') + "\"";
    const char *longQuoted = longQuote.c_str();
    CHECK(Next(&longQuoted).size() == 1023);
    std::string escapedQuotes = "\"" + std::string(1022, 'e') + "\"\"\"\"x\"";
    const char *escaped = escapedQuotes.c_str();
    CHECK(Next(&escaped).size() == 1023);
    Com_SetCSV(0);
    Com_EndParseSession();
}

// Checks sessions, prefixes, script messages and per thread contexts.
static void TestSessions()
{
    Com_ResetParseSessions();
    const int errors = g_errors;
    Com_EndParseSession();
    CHECK(g_errors == errors + 1 && g_parse[0].parseInfoNum == 0);
    Com_ScriptError("plain %d", 1);
    CHECK(g_lastMessage == "plain 1");
    Com_ScriptWarning("warn %s", "x");
    CHECK(g_lastMessage == "warn x");
    Com_ScriptErrorDrop("drop %d", 2);
    CHECK(g_lastMessage == "drop 2");
    Com_BeginParseSession("prefix.cfg");
    Com_SetScriptErrorPrefix("E: ");
    Com_SetScriptWarningPrefix("W: ");
    CHECK(!std::strcmp(Com_GetScriptErrorPrefix(), "E: ") && !std::strcmp(Com_GetScriptWarningPrefix(), "W: "));
    Com_ScriptError("bad %d", 3);
    CHECK(g_lastMessage == "W: File prefix.cfg, line 1: bad 3");
    Com_ScriptWarning("odd");
    CHECK(g_lastMessage == "W: File prefix.cfg, line 1: odd");
    Com_ScriptErrorDrop("fatal");
    CHECK(g_lastMessage == "E: File prefix.cfg, line 1: fatal");
    Com_EndParseSession();

    for (int i = 0; i < 15; ++i)
        Com_BeginParseSession("nested");
    const int prints = g_prints;
    Com_BeginParseSession("overflow");
    CHECK(g_errors == errors + 4 && g_prints == prints + 16 && g_parse[0].parseInfoNum == 15);
    Com_ResetParseSessions();

    for (int kind = 1; kind < 4; ++kind)
    {
        g_threadKind = kind;
        Com_BeginParseSession("thread");
        CHECK(g_parse[kind].parseInfoNum == 1);
        Com_EndParseSession();
    }
    g_threadKind = 0;
}

// Checks refused assertions and the missing thread context.
static void TestRefusedAsserts()
{
    std::signal(SIGTRAP, CountTrap);
    g_assertResult = false;
    Com_ResetParseSessions();
    int traps = g_traps;
    Com_SetScriptErrorPrefix("x");
    Com_SetScriptWarningPrefix("x");
    Com_GetScriptErrorPrefix();
    Com_GetScriptWarningPrefix();
    CHECK(g_traps == traps + 4);
    Com_BeginParseSession("asserts");
    traps = g_traps;
    Com_SetScriptErrorPrefix(nullptr);
    Com_SetScriptWarningPrefix(nullptr);
    CHECK(g_traps == traps + 2);
    const char *text = "a";
    com_parse_mark_t mark;
    traps = g_traps;
    Com_ParseSetMark(nullptr, &mark);
    CHECK(g_traps == traps + 1);
    Com_ParseSetMark(&text, nullptr);
    Com_ParseSetMark(&text, &mark);
    Com_ParseReturnToMark(&text, nullptr);
    Com_ParseReturnToMark(nullptr, &mark);
    CHECK(g_traps == traps + 4);
    traps = g_traps;
    CHECK(Com_ParseExt(nullptr, 1)->token[0] == 0 && g_traps == traps + 1);
    traps = g_traps;
    g_threadKind = 9;
    CHECK(Com_GetParseThreadInfo() == &g_parse[0] && g_traps == traps + 1);
    g_threadKind = 0;
    Com_EndParseSession();
    g_assertResult = true;
    std::signal(SIGTRAP, SIG_DFL);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestSpaceDelimited();
    TestPunctuated();
    TestLines();
    TestMarksAndSections();
    TestCsv();
    TestSessions();
    TestRefusedAsserts();
    if (g_failures)
    {
        std::fprintf(stderr, "parse_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: parser (%d checks)\n", g_checks);
    return 0;
}
