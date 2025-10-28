// I am creating my own "Html Parser for building my own browser in C++20".
// This is the very first step in browser.
//
// Features:
//  - Tokenizer (tags, end-tags, text, comments, doctype)
//  - Attribute parsing (quoted and unquoted values)
//  - Basic entity decoding for &amp; &lt; &gt; &quot; &apos;
//  - DOM tree: Document, Element, Text, Comment nodes
//  - Void-element handling (br, img, input, meta, link, etc.)
//  - Special raw-text handling for <script> and <style>
//  - Pretty-printing of the parsed DOM
//  - Example usage and tests in main()
//
// For Compiling:
//   g++ -std=c++20 -O2 html_parser.cpp -o html_parser
//                      or
//   clang++ -std=c++20 -O2 html_parser.cpp -o html_parser
// Run:
//   ./html_parser

#include <algorithm>
#include <cctype>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <functional>

using AttrMap = std::unordered_map<std::string, std::string>;

// --------------------------- Node Types ----------------------------------

struct Node {
    enum class Type { Document, Element, Text, Comment };
    Type type;
    explicit Node(Type t) : type(t) {}
    virtual ~Node() = default;
};

struct Document : Node {
    std::vector<std::unique_ptr<Node>> children;
    Document() : Node(Type::Document) {}
};

struct Element : Node {
    std::string tag; // lower-case
    AttrMap attrs;
    std::vector<std::unique_ptr<Node>> children;
    bool self_closing = false;
    Element(std::string t) : Node(Type::Element), tag(std::move(t)) {}
};

struct Text : Node {
    std::string text;
    explicit Text(std::string s) : Node(Type::Text), text(std::move(s)) {}
};

struct Comment : Node {
    std::string text;
    explicit Comment(std::string s) : Node(Type::Comment), text(std::move(s)) {}
};

// --------------------------- Utilities -----------------------------------

static inline std::string to_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(std::tolower(c));
    return out;
}

static inline bool starts_with(std::string_view s, std::string_view prefix) {
    return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

static inline std::string decode_entities(std::string_view in) {
    // Very small decoder for common entities used in HTML text.
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '&') {
            // find semicolon
            size_t semi = in.find(';', i+1);
            if (semi == std::string_view::npos) { out.push_back('&'); continue; }
            std::string_view ent = in.substr(i+1, semi - (i+1));
            if (ent == "lt") out.push_back('<');
            else if (ent == "gt") out.push_back('>');
            else if (ent == "amp") out.push_back('&');
            else if (ent == "quot") out.push_back('"');
            else if (ent == "apos") out.push_back('\'');
            else if (!ent.empty() && ent[0] == '#') {
                // Numeric reference: decimal or hex
                if (ent.size() > 1 && ent[1] == 'x') {
                    unsigned int code = 0;
                    for (size_t j = 2; j < ent.size(); ++j) {
                        char ch = ent[j];
                        code *= 16;
                        if (ch >= '0' && ch <= '9') code += ch - '0';
                        else if (ch >= 'a' && ch <= 'f') code += 10 + ch - 'a';
                        else if (ch >= 'A' && ch <= 'F') code += 10 + ch - 'A';
                        else { code = '?'; break; }
                    }
                    out.push_back(static_cast<char>(code));
                } else {
                    unsigned int code = 0;
                    for (size_t j = 1; j < ent.size(); ++j) {
                        char ch = ent[j];
                        if (!(ch >= '0' && ch <= '9')) { code = '?'; break; }
                        code = code * 10 + (ch - '0');
                    }
                    out.push_back(static_cast<char>(code));
                }
            } else {
                // Unknown entity => emit as-is (including & ; )
                out.push_back('&');
                out.append(ent);
                out.push_back(';');
            }
            i = semi; // skip to semicolon
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// Set of HTML void elements (don't have end tags in HTML):
static inline bool is_void_element(std::string_view tag) {
    static const std::vector<std::string> voids = {
        "area","base","br","col","embed","hr","img","input",
        "link","meta","param","source","track","wbr"
    };
    for (auto &v : voids) if (tag == v) return true;
    return false;
}

// Elements that treat their content as raw text until closing tag
static inline bool is_raw_text_element(std::string_view tag) {
    return tag == "script" || tag == "style";
}

// --------------------------- Tokenizer -----------------------------------

struct Token {
    enum class Type { StartTag, EndTag, Text, Comment, Doctype, EOFToken } type;
    std::string tag_name; // for StartTag/EndTag
    AttrMap attrs;        // for StartTag
    bool self_closing = false; // for StartTag
    std::string text;     // for Text/Comment/Doctype
};

class Tokenizer {
    std::string_view input;
    size_t pos = 0;
public:
    explicit Tokenizer(std::string_view s) : input(s), pos(0) {}

    bool eof() const { return pos >= input.size(); }

    char peek() const { return eof() ? '\0' : input[pos]; }
    char get() { return eof() ? '\0' : input[pos++]; }

    void skip_space() {
        while (!eof() && std::isspace(static_cast<unsigned char>(peek()))) ++pos;
    }

    Token next() {
        if (eof()) return Token{Token::Type::EOFToken, {}, {}, false, {}};
        if (peek() == '<') {
            // could be comment, doctype, end tag, or start tag
            if (starts_with(input.substr(pos), "<!--")) {
                // comment
                pos += 4; // skip <!--
                size_t end = input.find("-->", pos);
                std::string txt;
                if (end == std::string_view::npos) {
                    txt = std::string(input.substr(pos));
                    pos = input.size();
                } else {
                    txt = std::string(input.substr(pos, end - pos));
                    pos = end + 3;
                }
                return Token{Token::Type::Comment, {}, {}, false, txt};
            }
            if (starts_with(input.substr(pos), "<!DOCTYPE") || starts_with(input.substr(pos), "<!doctype")) {
                // read until >
                size_t gt = input.find('>', pos);
                std::string txt;
                if (gt == std::string_view::npos) {
                    txt = std::string(input.substr(pos+2));
                    pos = input.size();
                } else {
                    txt = std::string(input.substr(pos+2, gt - (pos+2)));
                    pos = gt + 1;
                }
                return Token{Token::Type::Doctype, {}, {}, false, txt};
            }
            if (starts_with(input.substr(pos), "</")) {
                // end tag
                pos += 2;
                // read tag name
                size_t start = pos;
                while (!eof()) {
                    char c = peek();
                    if (std::isspace(static_cast<unsigned char>(c)) || c == '>') break;
                    ++pos;
                }
                std::string name = to_lower(input.substr(start, pos - start));
                // skip to '>'
                size_t gt = input.find('>', pos);
                if (gt == std::string_view::npos) pos = input.size(); else pos = gt + 1;
                return Token{Token::Type::EndTag, name, {}, false, {}};
            }
            // start tag
            pos += 1; // skip '<'
            size_t start = pos;
            // tag name
            while (!eof()) {
                char c = peek();
                if (std::isspace(static_cast<unsigned char>(c)) || c == '>' || c == '/') break;
                ++pos;
            }
            std::string name = to_lower(input.substr(start, pos - start));
            Token tok; tok.type = Token::Type::StartTag; tok.tag_name = name;
            // attributes
            while (!eof()) {
                skip_space();
                char c = peek();
                if (c == '/') { // self-closing maybe
                    get();
                    if (peek() == '>') { get(); tok.self_closing = true; break; }
                    continue;
                }
                if (c == '>') { get(); break; }
                if (c == '\0') break;
                // attribute name
                size_t an_start = pos;
                while (!eof()) {
                    char a = peek();
                    if (std::isspace(static_cast<unsigned char>(a)) || a == '=' || a == '>' || a == '/') break;
                    ++pos;
                }
                std::string attr_name = to_lower(input.substr(an_start, pos - an_start));
                skip_space();
                std::string attr_value;
                if (peek() == '=') {
                    get(); // '='
                    skip_space();
                    char q = peek();
                    if (q == '"' || q == '\'') {
                        get(); // skip quote
                        size_t val_start = pos;
                        while (!eof() && peek() != q) ++pos;
                        attr_value = std::string(input.substr(val_start, pos - val_start));
                        if (peek() == q) get();
                    } else {
                        // unquoted attribute value: until space or >
                        size_t val_start = pos;
                        while (!eof() && !std::isspace(static_cast<unsigned char>(peek())) && peek() != '>') ++pos;
                        attr_value = std::string(input.substr(val_start, pos - val_start));
                    }
                } else {
                    // boolean attribute
                    attr_value = "";
                }
                tok.attrs.emplace(std::move(attr_name), std::move(attr_value));
            }
            return tok;
        } else {
            // text until next '<'
            size_t start = pos;
            size_t next_lt = input.find('<', pos);
            if (next_lt == std::string_view::npos) { pos = input.size(); return Token{Token::Type::Text, {}, {}, false, std::string(input.substr(start))}; }
            pos = next_lt;
            return Token{Token::Type::Text, {}, {}, false, std::string(input.substr(start, next_lt - start))};
        }
    }
};

// --------------------------- Parser --------------------------------------

class Parser {
    Tokenizer tok;
    Token cur;
    std::unique_ptr<Document> doc;
public:
    explicit Parser(std::string_view s) : tok(s) { advance(); doc = std::make_unique<Document>(); }

    void advance() { cur = tok.next(); }

    std::unique_ptr<Document> parse() {
        std::vector<Element*> stack; // pointer to current element chain (rootless)
        while (cur.type != Token::Type::EOFToken) {
            switch (cur.type) {
                case Token::Type::Text: {
                    std::string t = decode_entities(std::string_view(cur.text));
                    if (!t.empty()) {
                        auto txt = std::make_unique<Text>(std::move(t));
                        if (stack.empty()) doc->children.push_back(std::move(txt));
                        else stack.back()->children.push_back(std::move(txt));
                    }
                    advance();
                    break;
                }
                case Token::Type::Comment: {
                    auto c = std::make_unique<Comment>(std::move(cur.text));
                    if (stack.empty()) doc->children.push_back(std::move(c));
                    else stack.back()->children.push_back(std::move(c));
                    advance();
                    break;
                }
                case Token::Type::Doctype: {
                    // Represent doctype as comment-like node for simplicity
                    auto c = std::make_unique<Comment>(std::string("!DOCTYPE ") + cur.text);
                    doc->children.push_back(std::move(c));
                    advance();
                    break;
                }
                case Token::Type::StartTag: {
                    std::string tag = cur.tag_name;
                    auto el = std::make_unique<Element>(tag);
                    el->attrs = cur.attrs;
                    el->self_closing = cur.self_closing || is_void_element(tag);

                    // raw text elements: their content is treated as a single text node until closing tag
                    if (is_raw_text_element(tag)) {
                        // collect raw until matching </tag>
                        std::string raw;
                        advance();
                        while (cur.type != Token::Type::EOFToken) {
                            if (cur.type == Token::Type::EndTag && cur.tag_name == tag) { advance(); break; }
                            if (cur.type == Token::Type::Text) raw += cur.text;
                            else if (cur.type == Token::Type::Comment) raw += std::string("<!--") + cur.text + "-->";
                            else if (cur.type == Token::Type::StartTag) {
                                // include literal markup
                                raw += "<" + cur.tag_name + ">";
                            }
                            advance();
                        }
                        // do not decode entities inside raw elements (JS/CSS might rely on &)
                        el->children.push_back(std::make_unique<Text>(std::move(raw)));
                        if (stack.empty()) doc->children.push_back(std::move(el));
                        else stack.back()->children.push_back(std::move(el));
                        break;
                    }

                    // normal element
                    Element* elptr = el.get();
                    if (stack.empty()) doc->children.push_back(std::move(el));
                    else stack.back()->children.push_back(std::move(el));
                    if (!elptr->self_closing) {
                        stack.push_back(elptr);
                    }
                    advance();
                    break;
                }
                case Token::Type::EndTag: {
                    std::string tag = cur.tag_name;
                    // pop stack until matching tag found (handles some malformed HTML gracefully)
                    bool found = false;
                    for (int i = (int)stack.size()-1; i >= 0; --i) {
                        if (stack[i]->tag == tag) {
                            stack.resize(i);
                            found = true;
                            break;
                        }
                    }
                    // if not found, ignore end tag
                    (void)found;
                    advance();
                    break;
                }
                case Token::Type::EOFToken: break;
            }
        }
        return std::move(doc);
    }
};

// --------------------------- Printing Helpers ----------------------------

void print_indent(int n) {
    for (int i = 0; i < n; ++i) std::cout.put(' ');
}

void print_node(const Node* node, int depth = 0) {
    switch (node->type) {
        case Node::Type::Document: {
            const Document* d = static_cast<const Document*>(node);
            std::cout << "Document\n";
            for (auto &c : d->children) print_node(c.get(), depth+2);
            break;
        }
        case Node::Type::Element: {
            const Element* e = static_cast<const Element*>(node);
            print_indent(depth);
            std::cout << "<" << e->tag;
            for (auto &kv : e->attrs) std::cout << " " << kv.first << "=\"" << kv.second << "\"";
            std::cout << ">";
            if (e->self_closing) std::cout << " (self-closing)";
            std::cout << "\n";
            for (auto &c : e->children) print_node(c.get(), depth+2);
            print_indent(depth);
            if (!e->self_closing) std::cout << "</" << e->tag << ">\n";
            break;
        }
        case Node::Type::Text: {
            const Text* t = static_cast<const Text*>(node);
            print_indent(depth);
            // trim purely whitespace text nodes when printing to reduce noise
            auto s = t->text;
            bool only_ws = true;
            for (char ch : s) if (!std::isspace(static_cast<unsigned char>(ch))) { only_ws = false; break; }
            if (only_ws) std::cout << "(whitespace)\n";
            else std::cout << "Text: '" << s << "'\n";
            break;
        }
        case Node::Type::Comment: {
            const Comment* c = static_cast<const Comment*>(node);
            print_indent(depth);
            std::cout << "<!--" << c->text << "-->\n";
            break;
        }
    }
}

// --------------------------- Example & Tests ------------------------------

int main() {
    std::string sample = R"HTML(
<!DOCTYPE html>
<html lang="en">
  <head>
    <meta charset="utf-8">
    <title>Example &amp; Demo</title>
    <!-- head comment -->
    <style>body { color: red; }</style>
  </head>
  <body>
    <h1 class=title>Hi, I am Abhishek &lt;friend&gt;!</h1>
    <img src="photo.jpg" alt='photo' />
    <p>Paragraph with <strong>bold</strong> and <em>italic</em> text.</p>
    <script>console.log("<script> inside script should not break parser");</script>
    <div>
      <input type="text" disabled>
      Text node with &quot;quotes&quot; and numeric entity: &#65;.
    </div>
    <!-- bottom comment -->
  </body>
</html>
)HTML";

    Parser p(sample);
    auto doc = p.parse();
    print_node(doc.get());

    std::cout << "\n=== Serialization (simple) ===\n";
    // Quick serializer to re-create markup (very basic)
    std::function<void(const Node*)> serialize = [&](const Node* node){
        switch (node->type) {
            case Node::Type::Document: {
                for (auto &c : static_cast<const Document*>(node)->children) serialize(c.get());
                break;
            }
            case Node::Type::Element: {
                const Element* e = static_cast<const Element*>(node);
                std::cout << "<" << e->tag;
                for (auto &kv : e->attrs) std::cout << " " << kv.first << "=\"" << kv.second << "\"";
                if (e->self_closing) { std::cout << "/>"; return; }
                std::cout << ">";
                for (auto &c : e->children) serialize(c.get());
                std::cout << "</" << e->tag << ">";
                break;
            }
            case Node::Type::Text: {
                std::cout << static_cast<const Text*>(node)->text;
                break;
            }
            case Node::Type::Comment: {
                std::cout << "<!--" << static_cast<const Comment*>(node)->text << "-->";
                break;
            }
        }
    };
    serialize(doc.get());
    std::cout << "\n";

    return 0;
}



/*
* ===============================================================================
*   Steps of a Browser Engine (A very high level view), it's only for myself 
* ===============================================================================
*
* 1. Input Handling
*    - Load HTML from file, memory, or network (HTTP GET)
*    - Normalize encoding (UTF-8)
*    - Strip BOM, normalize line endings
*
* 2. HTML Tokenization
*    - Implement a tokenizer (lexer) that converts raw text → tokens
*      e.g. StartTag, EndTag, Text, Comment, Doctype, Attribute, etc.
*    - Handle quoted/unquoted attributes, self-closing tags, entities (&amp;, &lt;, etc.)
*
* 3. HTML Parsing
*    - Consume tokens and build a DOM tree (Document Object Model)
*    - Support element nesting, implied tags (<html>, <body>, etc.)
*    - Track parent-child relationships and node types
*    - Attach attributes and text nodes
*
* 4. DOM Construction
*    - Create classes: Document, Element, Text, Comment
*    - Store children in vectors, allow traversal, serialization, etc.
*    - Expose basic DOM API (getElementById, querySelector)
*
* 5. CSS Tokenization
*    - Read inline <style> or external .css files
*    - Tokenize CSS: selectors, braces, properties, values, semicolons
*
* 6. CSS Parsing
*    - Build a CSSOM (CSS Object Model)
*    - Represent each rule as: { selector → [property:value, ...] }
*    - Support simple selectors: element, class, id
*    - Parse numeric, color, and string values
*
* 7. Style Resolution
*    - Combine CSSOM + DOM → Styled Tree
*    - For each element, find matching CSS rules
*    - Apply cascading rules (specificity, order, inheritance)
*    - Compute final “computed style” (font-size, color, display, etc.)
*
* 8. Layout Tree Construction
*    - Filter visible elements (ignore <head>, <meta>, etc.)
*    - Build layout tree representing visual boxes
*    - Determine display type (block, inline)
*    - Create a rectangular model (x, y, width, height)
*
* 9. Layout / Reflow
*    - Recursively calculate positions and sizes
*    - Block layout: stack vertically
*    - Inline layout: flow text horizontally, wrap lines
*    - Handle margins, padding, borders
*
* 10. Painting
*     - Traverse layout tree
*     - Convert each box into draw commands (rectangles, text, images)
*     - Use 2D graphics library (e.g. SDL2, Cairo, Skia)
*     - Draw backgrounds, borders, and text
*
* 11. Compositing
*     - Combine painted layers (e.g., overlapping elements)
*     - Handle z-index, opacity, transformations
*     - Render final bitmap to window surface
*
* 12. JavaScript Engine (Optional Advanced)
*     - Embed an interpreter (e.g., QuickJS, Duktape)
*     - Expose DOM bindings (document, window, events)
*     - Handle JS modifying DOM → trigger reflow/repaint
*
* 13. Networking
*     - Implement HTTP(S) client to fetch external resources
*     - Support redirects, caching, gzip, content-type detection
*
* 14. Event Loop
*     - Main loop: handle input, network, timers, JS tasks
*     - Re-render when DOM or style changes
*     - Dispatch mouse/keyboard events to DOM elements
*
* 15. Rendering Engine Integration
*     - Separate modules:
*        - Parser Layer (HTML, CSS)
*        - DOM / CSSOM Layer
*        - Style Engine
*        - Layout Engine
*        - Paint / Compositor
*        - JS Engine (optional)
*        - Network / Event Loop
*
* 16. Window System Integration
*     - Create native window (SDL, GLFW, Qt, etc.)
*     - Render output surface
*     - Handle window resize → trigger reflow
*
* 17. Optimizations (Optional Advanced)
*     - Caching of style and layout
*     - Lazy parsing for large documents
*     - Off-screen rendering, GPU acceleration
*
* ============================================================
*   Summary Flow:
*   HTML → Tokens → DOM
*   CSS → Tokens → CSSOM
*   DOM + CSSOM → Styled Tree
*   Styled Tree → Layout Tree → Paint → Display
* ============================================================
* For my understanding of "How actually browser works under the Hood".
*/
