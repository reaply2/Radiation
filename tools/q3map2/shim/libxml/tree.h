#pragma once
// The few functions of libxml2 that q3map2 uses to send its messages. A node
// writes itself as text when something is added to it, so there is no tree.
#include <cstring>
#include <string>

using xmlChar = unsigned char;

struct _xmlNode {
    std::string name, attributes, inside;
};
using xmlNode = _xmlNode;
using xmlNodePtr = xmlNode*;
struct xmlDoc {
    xmlNodePtr children = nullptr;
};
using xmlDocPtr = xmlDoc*;
struct xmlBuffer {
    unsigned use = 0;
    xmlChar* content = nullptr;
    std::string text;
};
using xmlBufferPtr = xmlBuffer*;

inline std::string xml_text(const xmlChar* text) { return text ? reinterpret_cast<const char*>(text) : ""; }

inline std::string xml_escaped(const xmlChar* text) {
    std::string out;
    for (const char c : xml_text(text)) {
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

inline std::string xml_written(const xmlNode& node) { return "<" + node.name + node.attributes + ">" + node.inside + "</" + node.name + ">"; }

inline xmlDocPtr xmlNewDoc(const xmlChar*) { return new xmlDoc; }
inline xmlNodePtr xmlNewNode(void*, const xmlChar* name) { return new xmlNode{xml_text(name), {}, {}}; }
inline xmlNodePtr xmlNewDocRawNode(xmlDocPtr, void*, const xmlChar* name, const xmlChar*) { return xmlNewNode(nullptr, name); }
inline void xmlNodeAddContent(xmlNodePtr node, const xmlChar* text) { node->inside += xml_escaped(text); }
inline void xmlSetProp(xmlNodePtr node, const xmlChar* name, const xmlChar* value) { node->attributes += " " + xml_text(name) + "=\"" + xml_escaped(value) + "\""; }

// The document at the top only collects what was sent. Nobody reads it.
inline void xmlAddChild(xmlNodePtr parent, xmlNodePtr child) {
    if (parent->name != "q3map_feedback") parent->inside += xml_written(*child);
}
inline xmlBufferPtr xmlBufferCreate() { return new xmlBuffer; }
inline void xmlBufferFree(xmlBufferPtr buffer) { delete buffer; }
inline void xmlNodeDump(xmlBufferPtr buffer, xmlDocPtr, xmlNodePtr node, int, int) {
    buffer->text += xml_written(*node);
    buffer->use = static_cast<unsigned>(buffer->text.size());
    buffer->content = reinterpret_cast<xmlChar*>(buffer->text.data());
}
