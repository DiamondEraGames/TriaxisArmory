// TriaxisArmory for Unity - Diamond Era Games
// A small JSON reader and writer (the manifest, requests, results and heartbeats the Blender add-on shares with us).
// Plain C#: no UnityEngine, so the core can be tested outside Unity.

using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.Text;

namespace DiamondEraGames.TriaxisArmory.Core
{
    /// <summary>A JSON object that keeps its keys in the order they were added.</summary>
    public sealed class JObject : IEnumerable<KeyValuePair<string, object>>
    {
        readonly List<KeyValuePair<string, object>> entries = new List<KeyValuePair<string, object>>();

        public JObject Add(string key, object value)
        {
            for (int i = 0; i < entries.Count; i++)
            {
                if (entries[i].Key == key)
                {
                    entries[i] = new KeyValuePair<string, object>(key, value);
                    return this;
                }
            }
            entries.Add(new KeyValuePair<string, object>(key, value));
            return this;
        }

        public object this[string key]
        {
            get
            {
                foreach (var entry in entries)
                    if (entry.Key == key) return entry.Value;
                return null;
            }
            set { Add(key, value); }
        }

        public bool Has(string key)
        {
            foreach (var entry in entries)
                if (entry.Key == key) return true;
            return false;
        }

        public int Count => entries.Count;

        public string Str(string key, string fallback = "") => this[key] is string s ? s : fallback;

        public double Num(string key, double fallback = 0.0)
        {
            object v = this[key];
            if (v is double d) return d;
            if (v is long l) return l;
            if (v is int i) return i;
            if (v is float f) return f;
            return fallback;
        }

        public bool Bool(string key, bool fallback = false) => this[key] is bool b ? b : fallback;

        public JObject Obj(string key) => this[key] as JObject;

        public List<object> List(string key) => this[key] as List<object>;

        public IEnumerator<KeyValuePair<string, object>> GetEnumerator() => entries.GetEnumerator();

        IEnumerator IEnumerable.GetEnumerator() => entries.GetEnumerator();
    }

    public static class Json
    {
        // ------------------------------------------------------------------------------------------------------------
        // Writing
        // ------------------------------------------------------------------------------------------------------------
        public static string Write(object value, bool pretty = true)
        {
            var sb = new StringBuilder(1024);
            WriteValue(sb, value, pretty, 0);
            if (pretty) sb.Append('\n');
            return sb.ToString();
        }

        static void Indent(StringBuilder sb, bool pretty, int depth)
        {
            if (!pretty) return;
            sb.Append('\n');
            sb.Append('\t', depth);
        }

        static void WriteValue(StringBuilder sb, object value, bool pretty, int depth)
        {
            switch (value)
            {
                case null:
                    sb.Append("null");
                    return;
                case string s:
                    WriteString(sb, s);
                    return;
                case bool b:
                    sb.Append(b ? "true" : "false");
                    return;
                case float f:
                    sb.Append(Number(f));
                    return;
                case double d:
                    sb.Append(Number(d));
                    return;
                case int i:
                    sb.Append(i.ToString(CultureInfo.InvariantCulture));
                    return;
                case long l:
                    sb.Append(l.ToString(CultureInfo.InvariantCulture));
                    return;
                case uint u:
                    sb.Append(u.ToString(CultureInfo.InvariantCulture));
                    return;
                case JObject obj:
                {
                    sb.Append('{');
                    bool first = true;
                    foreach (var entry in obj)
                    {
                        if (!first) sb.Append(',');
                        first = false;
                        Indent(sb, pretty, depth + 1);
                        WriteString(sb, entry.Key);
                        sb.Append(pretty ? ": " : ":");
                        WriteValue(sb, entry.Value, pretty, depth + 1);
                    }
                    if (!first) Indent(sb, pretty, depth);
                    sb.Append('}');
                    return;
                }
                case IDictionary dict:
                {
                    var obj = new JObject();
                    foreach (DictionaryEntry entry in dict) obj.Add(Convert.ToString(entry.Key, CultureInfo.InvariantCulture), entry.Value);
                    WriteValue(sb, obj, pretty, depth);
                    return;
                }
                case float[] floats:
                {
                    // numbers stay on one line (matrices, colors)
                    sb.Append('[');
                    for (int i = 0; i < floats.Length; i++)
                    {
                        if (i > 0) sb.Append(pretty ? ", " : ",");
                        sb.Append(Number(floats[i]));
                    }
                    sb.Append(']');
                    return;
                }
                case double[] doubles:
                {
                    sb.Append('[');
                    for (int i = 0; i < doubles.Length; i++)
                    {
                        if (i > 0) sb.Append(pretty ? ", " : ",");
                        sb.Append(Number(doubles[i]));
                    }
                    sb.Append(']');
                    return;
                }
                case IEnumerable list:
                {
                    sb.Append('[');
                    bool first = true;
                    foreach (object item in list)
                    {
                        if (!first) sb.Append(',');
                        first = false;
                        Indent(sb, pretty, depth + 1);
                        WriteValue(sb, item, pretty, depth + 1);
                    }
                    if (!first) Indent(sb, pretty, depth);
                    sb.Append(']');
                    return;
                }
                default:
                    WriteString(sb, Convert.ToString(value, CultureInfo.InvariantCulture));
                    return;
            }
        }

        public static string Number(double d)
        {
            if (double.IsNaN(d) || double.IsInfinity(d)) return "0";
            if (Math.Abs(d - Math.Round(d)) < 1e-12 && Math.Abs(d) < 1e15)
                return ((long)Math.Round(d)).ToString(CultureInfo.InvariantCulture);
            return d.ToString("R", CultureInfo.InvariantCulture);
        }

        public static string Number(float f)
        {
            if (float.IsNaN(f) || float.IsInfinity(f)) return "0";
            if (Math.Abs(f - Math.Round(f)) < 1e-9 && Math.Abs(f) < 1e7)
                return ((long)Math.Round(f)).ToString(CultureInfo.InvariantCulture);
            return f.ToString("R", CultureInfo.InvariantCulture);
        }

        static void WriteString(StringBuilder sb, string s)
        {
            sb.Append('"');
            foreach (char c in s)
            {
                switch (c)
                {
                    case '"': sb.Append("\\\""); break;
                    case '\\': sb.Append("\\\\"); break;
                    case '\n': sb.Append("\\n"); break;
                    case '\r': sb.Append("\\r"); break;
                    case '\t': sb.Append("\\t"); break;
                    case '\b': sb.Append("\\b"); break;
                    case '\f': sb.Append("\\f"); break;
                    default:
                        if (c < 0x20) sb.Append("\\u").Append(((int)c).ToString("x4", CultureInfo.InvariantCulture));
                        else sb.Append(c);
                        break;
                }
            }
            sb.Append('"');
        }

        // ------------------------------------------------------------------------------------------------------------
        // Reading: objects -> JObject, arrays -> List<object>, numbers -> double, strings, bools, null
        // ------------------------------------------------------------------------------------------------------------
        public static object Parse(string text)
        {
            if (text == null) throw new FormatException("no JSON text");
            int pos = 0;
            if (text.Length > 0 && text[0] == '﻿') pos = 1;   // a byte order mark
            object value = ParseValue(text, ref pos);
            SkipSpace(text, ref pos);
            if (pos != text.Length) throw new FormatException("text after the JSON value at " + pos);
            return value;
        }

        public static JObject ParseObject(string text) =>
            Parse(text) as JObject ?? throw new FormatException("the JSON is not an object");

        static void SkipSpace(string t, ref int pos)
        {
            while (pos < t.Length && char.IsWhiteSpace(t[pos])) pos++;
        }

        static object ParseValue(string t, ref int pos)
        {
            SkipSpace(t, ref pos);
            if (pos >= t.Length) throw new FormatException("unexpected end of JSON");
            char c = t[pos];
            if (c == '{') return ParseObjectAt(t, ref pos);
            if (c == '[') return ParseArray(t, ref pos);
            if (c == '"') return ParseString(t, ref pos);
            if (c == 't' && string.CompareOrdinal(t, pos, "true", 0, 4) == 0) { pos += 4; return true; }
            if (c == 'f' && string.CompareOrdinal(t, pos, "false", 0, 5) == 0) { pos += 5; return false; }
            if (c == 'n' && string.CompareOrdinal(t, pos, "null", 0, 4) == 0) { pos += 4; return null; }
            return ParseNumber(t, ref pos);
        }

        static JObject ParseObjectAt(string t, ref int pos)
        {
            var obj = new JObject();
            pos++;
            SkipSpace(t, ref pos);
            if (pos < t.Length && t[pos] == '}') { pos++; return obj; }
            while (true)
            {
                SkipSpace(t, ref pos);
                if (pos >= t.Length || t[pos] != '"') throw new FormatException("expected a key at " + pos);
                string key = ParseString(t, ref pos);
                SkipSpace(t, ref pos);
                if (pos >= t.Length || t[pos] != ':') throw new FormatException("expected ':' at " + pos);
                pos++;
                obj.Add(key, ParseValue(t, ref pos));
                SkipSpace(t, ref pos);
                if (pos >= t.Length) throw new FormatException("unexpected end of JSON object");
                if (t[pos] == ',') { pos++; continue; }
                if (t[pos] == '}') { pos++; return obj; }
                throw new FormatException("expected ',' or '}' at " + pos);
            }
        }

        static List<object> ParseArray(string t, ref int pos)
        {
            var list = new List<object>();
            pos++;
            SkipSpace(t, ref pos);
            if (pos < t.Length && t[pos] == ']') { pos++; return list; }
            while (true)
            {
                list.Add(ParseValue(t, ref pos));
                SkipSpace(t, ref pos);
                if (pos >= t.Length) throw new FormatException("unexpected end of JSON array");
                if (t[pos] == ',') { pos++; continue; }
                if (t[pos] == ']') { pos++; return list; }
                throw new FormatException("expected ',' or ']' at " + pos);
            }
        }

        static string ParseString(string t, ref int pos)
        {
            var sb = new StringBuilder();
            pos++;
            while (pos < t.Length)
            {
                char c = t[pos++];
                if (c == '"') return sb.ToString();
                if (c != '\\') { sb.Append(c); continue; }
                if (pos >= t.Length) break;
                char e = t[pos++];
                switch (e)
                {
                    case '"': sb.Append('"'); break;
                    case '\\': sb.Append('\\'); break;
                    case '/': sb.Append('/'); break;
                    case 'b': sb.Append('\b'); break;
                    case 'f': sb.Append('\f'); break;
                    case 'n': sb.Append('\n'); break;
                    case 'r': sb.Append('\r'); break;
                    case 't': sb.Append('\t'); break;
                    case 'u':
                        if (pos + 4 > t.Length) throw new FormatException("bad \\u escape");
                        sb.Append((char)int.Parse(t.Substring(pos, 4), NumberStyles.HexNumber, CultureInfo.InvariantCulture));
                        pos += 4;
                        break;
                    default: throw new FormatException("bad escape \\" + e);
                }
            }
            throw new FormatException("unterminated string");
        }

        static double ParseNumber(string t, ref int pos)
        {
            int start = pos;
            while (pos < t.Length && "+-0123456789.eE".IndexOf(t[pos]) >= 0) pos++;
            if (start == pos) throw new FormatException("unexpected character '" + t[pos] + "' at " + pos);
            return double.Parse(t.Substring(start, pos - start), NumberStyles.Float, CultureInfo.InvariantCulture);
        }
    }
}
