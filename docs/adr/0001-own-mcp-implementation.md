# 1. Our own small MCP implementation

Date: 2026-12-23. Status: accepted.

## Situation

`spline-mcp` must speak MCP revision 2026-07-28 over stdio and also answer the older `initialize` handshake. There is no official Tier 1 SDK for C++. We looked at these community libraries:

| Library | Licence | Newest revision | Remarks |
|---|---|---|---|
| 0xeb/fastmcpp | Apache-2.0 | 2026-07-28 | C++17, brings HTTP and OAuth that we do not need |
| GopherSecurity/gopher-mcp | Apache-2.0 | 2026-07-28 | needs libevent and OpenSSL |
| Neumann-Labs/mcp-cpp | GPL-3.0 | 2025-11-25 | older revision only |
| hkr04/cpp-mcp | MIT | 2025-03-26 | older revision only |
| bdcbqa314159/mcp-cpp-sdk | MIT | 2025-06-18 | older revision only |

## Decision

We write it ourselves on top of nlohmann/json. We need stdio, tools and nothing else. That is about 250 lines in `src/mcp/server.cpp`, plus a validator for the part of JSON Schema that our tools use.

## Consequences

- No network code ends up in the program.
- We follow new revisions of the specification ourselves. `tests/test_mcp.cpp` holds the rules we rely on.
- If we ever need HTTP or other MCP features, look at fastmcpp again first.
