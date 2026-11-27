# Use imported package targets rather than upstream's copied dependency targets.
# Both JSON serializers are compiled upstream even when nlohmann bindings are
# selected, so RapidJSON and Boost.JSON remain private build dependencies.
find_package(Boost CONFIG REQUIRED COMPONENTS
    algorithm container filesystem json lexical_cast numeric_conversion optional regex variant)
find_package(expected-lite CONFIG REQUIRED)
find_package(optional-lite CONFIG REQUIRED)
find_package(string-view-lite CONFIG REQUIRED)
find_package(variant-lite CONFIG REQUIRED)
find_package(fmt CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(RapidJSON CONFIG REQUIRED)

# The public nonstd types select their implementation by language level.
target_compile_features(jinja2cpp PUBLIC cxx_std_20)

set(JINJA2_PUBLIC_LIBS_INT
    nonstd::expected-lite
    nonstd::optional-lite
    nonstd::string-view-lite
    nonstd::variant-lite
    nlohmann_json::nlohmann_json
)
set(JINJA2_PRIVATE_LIBS_INT
    Boost::algorithm
    Boost::container
    Boost::filesystem
    Boost::json
    Boost::lexical_cast
    Boost::numeric_conversion
    Boost::optional
    Boost::regex
    Boost::variant
    fmt::fmt
    RapidJSON
)
