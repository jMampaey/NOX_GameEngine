# cmake/docs.cmake
# Doxygen API documentation for Nox. Optional: skipped if Doxygen isn't installed.
#
# Only docs/ and shared/include/ are published. documentation/ holds private
# working notes (design doc, roadmap, cheat sheet) and is deliberately left out.

find_package(Doxygen OPTIONAL_COMPONENTS dot)

if(NOT DOXYGEN_FOUND)
    message(STATUS "Doxygen not found - engine.docs target disabled")
    return()
endif()

# --- Project info ---
set(DOXYGEN_PROJECT_NAME        "Nox Engine")
set(DOXYGEN_PROJECT_BRIEF       "Modular C++ / D3D12 game engine")
set(DOXYGEN_OUTPUT_DIRECTORY    "${CMAKE_BINARY_DIR}/docs")

# --- Input ---
set(DOXYGEN_USE_MDFILE_AS_MAINPAGE "${CMAKE_SOURCE_DIR}/docs/mainpage.md")
set(DOXYGEN_FILE_PATTERNS       "*.hpp" "*.h" "*.md")
set(DOXYGEN_RECURSIVE           YES)
set(DOXYGEN_EXCLUDE_PATTERNS    "*/vcpkg_installed/*" "*/build/*" "*/out/*")
set(DOXYGEN_STRIP_FROM_PATH     "${CMAKE_SOURCE_DIR}")
set(DOXYGEN_STRIP_FROM_INC_PATH "${CMAKE_SOURCE_DIR}/shared/include")

# --- Internals kept off the site ---
# X-macro helpers that only live for one line before #undef, and
# implementation namespaces (*_detail) that aren't part of the API.
set(DOXYGEN_EXCLUDE_SYMBOLS
        "NOX_KEY_ENUM"
        "NOX_KEY_NAME"
        "NOX_GAMEPAD_BUTTON_ENUM"
        "NOX_GAMEPAD_BUTTON_NAME"
        "NOX_REFLECTION_SIMPLE_FIELD"
        "*_detail"
)

# --- What to extract ---
set(DOXYGEN_EXTRACT_ALL         NO)   # only documented members, so warnings mean something
set(DOXYGEN_EXTRACT_PRIVATE     NO)
set(DOXYGEN_EXTRACT_STATIC      YES)
set(DOXYGEN_JAVADOC_AUTOBRIEF   YES)  # first sentence of /// becomes @brief
set(DOXYGEN_BUILTIN_STL_SUPPORT YES)

# --- Warnings ---
set(DOXYGEN_WARN_IF_UNDOCUMENTED YES)
set(DOXYGEN_WARN_IF_DOC_ERROR    YES)
set(DOXYGEN_WARN_NO_PARAMDOC     YES)
set(DOXYGEN_WARN_LOGFILE         "${CMAKE_BINARY_DIR}/docs/doxygen_warnings.txt")

# --- Output ---
set(DOXYGEN_GENERATE_HTML       YES)
set(DOXYGEN_GENERATE_LATEX      NO)
set(DOXYGEN_GENERATE_TREEVIEW   YES)
set(DOXYGEN_HTML_COLORSTYLE     DARK)
set(DOXYGEN_SOURCE_BROWSER      YES)

# --- Graphs (only if Graphviz is installed) ---
if(DOXYGEN_DOT_FOUND)
    set(DOXYGEN_HAVE_DOT              YES)
    set(DOXYGEN_CLASS_GRAPH           YES)
    set(DOXYGEN_COLLABORATION_GRAPH   NO)   # noisy for an ECS codebase
    set(DOXYGEN_INCLUDE_GRAPH         YES)  # what each header includes
    set(DOXYGEN_INCLUDED_BY_GRAPH     YES)  # who includes each header
    set(DOXYGEN_DOT_GRAPH_MAX_NODES   40)
    set(DOXYGEN_DOT_IMAGE_FORMAT      svg)
    set(DOXYGEN_INTERACTIVE_SVG       YES)
endif()

# --- Module dependency graph (docs/modules.md) ---
# nox.dot is written here by 'cmake --graphviz' (nox graph / nox docs).
set(DOXYGEN_DOTFILE_DIRS        "${CMAKE_BINARY_DIR}/graph")

doxygen_add_docs(engine.docs
        "${CMAKE_SOURCE_DIR}/shared/include"
        "${CMAKE_SOURCE_DIR}/docs"
        COMMENT "Generating Nox API documentation"
)