using System.Text.Json;
using System.Text.RegularExpressions;

namespace Vitro.Settings;

// Shared by the runtime, resource checker and regression tests. Raw UI text (Loc.T)
// is not a message; Loc.F and the core's TrMessage use ICU MessageFormat.
public static class LocalizationValidation
{
    public static bool ValidTag(string tag) => tag.Length is > 0 and <= 32 && TagPattern.IsMatch(tag);

    // Constructed, not generated: tools/check-localization.ps1 compiles this file without source generators.
    private static readonly Regex TagPattern = new(@"\A[A-Za-z0-9]+(?:-[A-Za-z0-9]+)*\z", RegexOptions.CultureInvariant, TimeSpan.FromSeconds(1));

    // The kind of every argument an ICU MessageFormat message reads, by index; null when it is not a
    // message Vitro formats (unbalanced braces, a named argument, a type or style other than
    // {n}, {n, number}, {n, plural|selectordinal, ...}, {n, select, ...}). The same reader as
    // native/core/localization_format.h, so both runtimes accept the same translations.
    public static MessageArgKind[]? MessageArgs(string text) => new MessageScanner(text).Scan();

    // A translation may reorder and drop arguments but never read one the English message does
    // not pass, nor read it as another kind.
    public static bool MessageArgsMatch(string source, string translated)
    {
        var expected = MessageArgs(source);
        var actual = MessageArgs(translated);
        if (expected == null || actual == null || actual.Length > expected.Length) return false;
        for (int i = 0; i < actual.Length; i++)
        {
            if (actual[i] != MessageArgKind.Unused && actual[i] != expected[i]) return false;
        }
        return true;
    }

    public static string[] DuplicateKeys(string json)
    {
        using var document = JsonDocument.Parse(json);
        var duplicates = new List<string>();
        FindDuplicates(document.RootElement, "$", duplicates);
        return [.. duplicates];
    }

    private static void FindDuplicates(JsonElement value, string path, List<string> duplicates)
    {
        if (value.ValueKind == JsonValueKind.Object)
        {
            var seen = new HashSet<string>(StringComparer.Ordinal);
            foreach (var property in value.EnumerateObject())
            {
                string child = path + "." + property.Name;
                if (!seen.Add(property.Name)) duplicates.Add(child);
                FindDuplicates(property.Value, child, duplicates);
            }
        }
        else if (value.ValueKind == JsonValueKind.Array)
        {
            int index = 0;
            foreach (var child in value.EnumerateArray()) FindDuplicates(child, path + "[" + index++ + "]", duplicates);
        }
    }
}

public enum MessageArgKind { Unused, Text, Number }

internal sealed class MessageScanner(string text)
{
    private const int MaxDepth = 4;
    private const int MaxArgs = 8;
    private readonly List<MessageArgKind> _kinds = [];
    private int _pos;

    public MessageArgKind[]? Scan() => Message(0, false) && _pos == text.Length ? [.. _kinds] : null;

    private static bool Space(char ch) => ch is ' ' or '\t' or '\r' or '\n';
    private static bool WordChar(char ch) => ch is (>= 'a' and <= 'z') or (>= 'A' and <= 'Z') or (>= '0' and <= '9') or '=' or '_';

    private void SkipSpace()
    {
        while (_pos < text.Length && Space(text[_pos])) _pos++;
    }

    private string Word()
    {
        int start = _pos;
        while (_pos < text.Length && WordChar(text[_pos])) _pos++;
        return text[start.._pos];
    }

    private bool Expect(char ch)
    {
        SkipSpace();
        if (_pos >= text.Length || text[_pos] != ch) return false;
        _pos++;
        return true;
    }

    private bool Record(int index, MessageArgKind kind)
    {
        if (index >= MaxArgs) return false;
        while (_kinds.Count <= index) _kinds.Add(MessageArgKind.Unused);
        if (_kinds[index] != MessageArgKind.Unused && _kinds[index] != kind) return false;
        _kinds[index] = kind;
        return true;
    }

    // Text up to the end, or up to the '}' that closes a sub-message (left unread).
    private bool Message(int depth, bool inPlural)
    {
        if (depth > MaxDepth) return false;
        while (_pos < text.Length)
        {
            char ch = text[_pos];
            if (ch == '\'')
            {
                Apostrophe(inPlural);
            }
            else if (ch == '{')
            {
                _pos++;
                if (!Argument(depth)) return false;
            }
            else if (ch == '}')
            {
                return depth > 0;
            }
            else
            {
                _pos++;
            }
        }
        return depth == 0;
    }

    // '' is one apostrophe; '{', '}', '|' and, in a plural, '#' start quoted text up to the next
    // single apostrophe; any other apostrophe is itself (ICU's DOUBLE_OPTIONAL mode).
    private void Apostrophe(bool inPlural)
    {
        _pos++;
        if (_pos < text.Length && text[_pos] == '\'')
        {
            _pos++;
            return;
        }
        if (_pos >= text.Length) return;
        char next = text[_pos];
        if (next is not ('{' or '}' or '|') && !(inPlural && next == '#')) return;
        while (_pos < text.Length)
        {
            if (text[_pos] == '\'')
            {
                if (_pos + 1 < text.Length && text[_pos + 1] == '\'')
                {
                    _pos += 2;
                    continue;
                }
                _pos++;
                return;
            }
            _pos++;
        }
    }

    // After '{': "n}", "n, number}", "n, plural|selectordinal|select, selectors}".
    private bool Argument(int depth)
    {
        SkipSpace();
        int start = _pos;
        while (_pos < text.Length && text[_pos] is >= '0' and <= '9') _pos++;
        if (_pos - start != 1) return false; // named arguments and indexes past 9 are not used
        int index = text[start] - '0';
        SkipSpace();
        if (_pos < text.Length && text[_pos] == '}')
        {
            _pos++;
            return Record(index, MessageArgKind.Text);
        }
        if (!Expect(',')) return false;
        SkipSpace();
        string type = Word();
        if (type == "number") return Expect('}') && Record(index, MessageArgKind.Number);
        bool plural = type is "plural" or "selectordinal";
        if (!plural && type != "select") return false;
        if (!Record(index, plural ? MessageArgKind.Number : MessageArgKind.Text) || !Expect(',')) return false;
        bool other = false;
        while (true)
        {
            SkipSpace();
            if (_pos < text.Length && text[_pos] == '}')
            {
                _pos++;
                return other;
            }
            string selector = Word();
            if (selector.Length == 0 || selector.StartsWith("offset", StringComparison.Ordinal)) return false;
            other |= selector == "other";
            if (!Expect('{') || !Message(depth + 1, plural) || !Expect('}')) return false;
        }
    }
}
