# Runs spline-mcp as a client would: a real process, with pipes. Checks that
# stdout carries only answers and that the server ends when stdin closes.
set(root "${WORK}/project folder")
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${root}")
set(meta "\"_meta\":{\"io.modelcontextprotocol/protocolVersion\":\"2026-07-28\",\"io.modelcontextprotocol/clientCapabilities\":{}}")
file(WRITE "${WORK}/in.txt"
"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"server/discover\",\"params\":{${meta}}}
{\"jsonrpc\":\"2.0\",\"method\":\"notifications/other\"}
{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\",\"params\":{${meta}}}
{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"get_capabilities\",\"arguments\":{},${meta}}}
{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-11-25\",\"capabilities\":{},\"clientInfo\":{\"name\":\"t\",\"version\":\"1\"}}}
{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"ping\"}")
execute_process(COMMAND "${SERVER}" --headless --root "${root}"
    INPUT_FILE "${WORK}/in.txt" OUTPUT_FILE "${WORK}/out.txt" ERROR_VARIABLE log RESULT_VARIABLE code TIMEOUT 30)
if(NOT code EQUAL 0)
    message(FATAL_ERROR "The server ended with ${code}: ${log}")
endif()
file(READ "${WORK}/out.txt" raw)
if(raw MATCHES "\r")
    message(FATAL_ERROR "The answers contain carriage returns.")
endif()
string(REGEX MATCHALL "\n" breaks "${raw}")
list(LENGTH breaks count)
if(NOT count EQUAL 5)
    message(FATAL_ERROR "Expected 5 answers, got ${count}: ${raw}")
endif()
foreach(id RANGE 1 5)
    string(FIND "${raw}" "\n" end)
    string(SUBSTRING "${raw}" 0 ${end} line)
    math(EXPR end "${end} + 1")
    string(SUBSTRING "${raw}" ${end} -1 raw)
    string(JSON got GET "${line}" id)
    string(JSON type TYPE "${line}" result)
    if(NOT got EQUAL id OR NOT type STREQUAL "OBJECT")
        message(FATAL_ERROR "Answer ${id} is wrong: ${line}")
    endif()
endforeach()
