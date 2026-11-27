# Unsupported shapes keep precise diagnostics and the SWIG module's omission, error and interface rules hold.
# usage: cmake -DTOOL=<entropy-reflect> -DSOURCE_DIR=<EntropyCore> -DWORK_DIR=<build tree> -P CheckUnsupportedShapes.cmake
# COMMAND_FILE reuses this diagnostic checker for a complete command with an exact exit status.
if(DEFINED COMMAND_FILE)
    include("${COMMAND_FILE}")
    execute_process(COMMAND ${_entropy_command} TIMEOUT 90
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    set(_entropy_log "${_entropy_output}\n${_entropy_error}")
    if(NOT "${_entropy_result}" STREQUAL "${_entropy_expected_exit}"
       OR NOT _entropy_log MATCHES "${_entropy_expected_regex}")
        message(FATAL_ERROR "Expected exit ${_entropy_expected_exit} and '${_entropy_expected_regex}', got ${_entropy_result}\n${_entropy_log}")
    endif()
    message("${_entropy_log}")
    return()
endif()

foreach(_entropy_variable IN ITEMS TOOL SOURCE_DIR WORK_DIR)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckUnsupportedShapes: ${_entropy_variable} is required")
    endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")

set(_entropy_bind_dir "${SOURCE_DIR}/Tests/Reflect/Bind")
file(MAKE_DIRECTORY "${WORK_DIR}")
set(_entropy_header UnsupportedShapes)
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/${_entropy_header}.h\n")
file(READ "${_entropy_bind_dir}/flags.rsp" _entropy_flags)
string(STRIP "${_entropy_flags}" _entropy_flags)
string(APPEND _entropy_flags "\n-DENTROPY_REFLECT_PARSE\n-I${SOURCE_DIR}/src")
file(WRITE "${WORK_DIR}/parse.rsp" "${_entropy_flags}\n")
set(_entropy_response_file "${WORK_DIR}/parse.rsp")
set(_entropy_select --select entropy::class --select entropy::function --select entropy::field)

# Runs the tool for one case; the caller reads _entropy_result and _entropy_log
function(_entropy_generate case)
    file(REMOVE_RECURSE "${WORK_DIR}/${case}")
    execute_process(
        COMMAND "${TOOL}" --response-file "${_entropy_response_file}"
            --header-list "${WORK_DIR}/headers.txt" --output-dir "${WORK_DIR}/${case}/output"
            --source-root "${_entropy_bind_dir}" --name fixture --prefix Fx ${_entropy_select} ${ARGN}
        TIMEOUT 60 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(_entropy_result "${result}" PARENT_SCOPE)
    set(_entropy_log "${output}\n${error}" PARENT_SCOPE)
endfunction()

# Requires the run of the Reflect case to fail, with the diagnostic for the floating value argument; its error ends a run before the C and C# modules build
function(_entropy_expect_floating case)
    if(NOT "${_entropy_result}" STREQUAL "1")
        message(SEND_ERROR "CheckUnsupportedShapes: the ${case} case expected rejection exit 1, got ${_entropy_result}\n${_entropy_log}")
    endif()

    if(NOT _entropy_log MATCHES "error: annotated field 'Unsupported::floating' has a type the reflection table cannot spell")
        message(SEND_ERROR "CheckUnsupportedShapes: the ${case} case did not diagnose the floating value argument\n${_entropy_log}")
    endif()
endfunction()

# Generates one header under extra flag lines; the caller reads _entropy_result and _entropy_log
function(_entropy_generate_variant case header generator)
    file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/${header}.h\n")
    file(WRITE "${WORK_DIR}/${case}.rsp" "${_entropy_flags}\n")

    foreach(flag IN LISTS ARGN)
        file(APPEND "${WORK_DIR}/${case}.rsp" "${flag}\n")
    endforeach()

    set(_entropy_response_file "${WORK_DIR}/${case}.rsp")
    _entropy_generate(${case} --generate ${generator})
    set(_entropy_result "${_entropy_result}" PARENT_SCOPE)
    set(_entropy_log "${_entropy_log}" PARENT_SCOPE)
endfunction()

# Every omission a published compat record lists names an id, a qualified name, a reason and targets
function(_entropy_expect_complete_omissions case)
    set(path "${WORK_DIR}/${case}/output/fixture.compat.json")

    if(NOT EXISTS "${path}")
        message(SEND_ERROR "CheckUnsupportedShapes: the ${case} case published no compat record")
        return()
    endif()

    file(READ "${path}" compat)
    string(JSON type ERROR_VARIABLE error TYPE "${compat}" omissions)

    if(NOT type STREQUAL "ARRAY")
        return()
    endif()

    string(JSON count LENGTH "${compat}" omissions)

    if(count EQUAL 0)
        return()
    endif()

    math(EXPR last "${count} - 1")

    foreach(index RANGE 0 ${last})
        foreach(key IN ITEMS id qualified reason)
            string(JSON value GET "${compat}" omissions ${index} ${key})

            if("${value}" STREQUAL "")
                message(SEND_ERROR "CheckUnsupportedShapes: the ${case} compat omission ${index} has an empty ${key}")
            endif()
        endforeach()

        string(JSON target_count LENGTH "${compat}" omissions ${index} targets)

        if(target_count EQUAL 0)
            message(SEND_ERROR "CheckUnsupportedShapes: the ${case} compat omission ${index} lists no targets")
        endif()
    endforeach()
endfunction()

# Collects the ids of the compat omissions whose id and reason match and whose targets equal the expected list
function(_entropy_matching_omission_ids case id_regex reason_regex expected_targets out_variable)
    file(READ "${WORK_DIR}/${case}/output/fixture.compat.json" compat)
    set(matched "")
    string(JSON count LENGTH "${compat}" omissions)
    math(EXPR last "${count} - 1")

    foreach(index RANGE 0 ${last})
        string(JSON id GET "${compat}" omissions ${index} id)
        string(JSON reason GET "${compat}" omissions ${index} reason)
        string(JSON target_count LENGTH "${compat}" omissions ${index} targets)
        set(targets "")
        math(EXPR target_last "${target_count} - 1")

        foreach(target_index RANGE 0 ${target_last})
            string(JSON target GET "${compat}" omissions ${index} targets ${target_index})
            list(APPEND targets "${target}")
        endforeach()

        list(JOIN targets "," joined)

        if(id MATCHES "${id_regex}" AND reason MATCHES "${reason_regex}" AND joined STREQUAL "${expected_targets}")
            list(APPEND matched "${id}")
        endif()
    endforeach()

    set(${out_variable} "${matched}" PARENT_SCOPE)
endfunction()

function(_entropy_expect_omission case id_regex reason_regex expected_targets)
    _entropy_matching_omission_ids(${case} "${id_regex}" "${reason_regex}" "${expected_targets}" matched)

    if("${matched}" STREQUAL "")
        message(SEND_ERROR "CheckUnsupportedShapes: the ${case} compat lacks an omission with id '${id_regex}', reason '${reason_regex}' and targets '${expected_targets}'")
    endif()
endfunction()

# Builds one header through the SwigComparison pipeline; the owner source defines what the header only declares.
# _entropy_swig_csharp receives the C# outputs of the run.
function(_entropy_build_swig_case case header definitions)
    set(_entropy_swig_csharp "" PARENT_SCOPE)
    file(WRITE "${WORK_DIR}/${case}-owner.cpp" "#include \"${_entropy_bind_dir}/${header}.h\"\n${definitions}")
    entropy_reflect_swig_case(${case} HEADERS "${_entropy_bind_dir}/${header}.h"
        OWNER_SOURCES "${WORK_DIR}/${case}-owner.cpp" RESULT_VARIABLE result OUTPUT_VARIABLE output)

    if(NOT "${result}" STREQUAL "0")
        message(SEND_ERROR "CheckUnsupportedShapes: the SwigComparison pipeline rejected the ${case} header (${result})\n${output}")
        return()
    endif()

    include("${WORK_DIR}/${case}-swig/run-Release.cmake")
    set(csharp_files "")

    foreach(path IN LISTS cs)
        if(IS_DIRECTORY "${path}")
            file(GLOB listed "${path}/*.cs")
            list(APPEND csharp_files ${listed})
        else()
            list(APPEND csharp_files "${path}")
        endif()
    endforeach()

    set(_entropy_swig_csharp "${csharp_files}" PARENT_SCOPE)
endfunction()

# The definitions the declaration-only headers need once their wrappers are linked.
set(_entropy_rules_definitions [==[
namespace fixture {

MoveOnly makeMoveOnly() {
    return MoveOnly{};
}

int takeIntPointer(int*) {
    return 0;
}

int* returnIntPointer() {
    return nullptr;
}

const Pinned& PinnedOwner::pinned() const {
    static Pinned value;
    return value;
}

SharedDirector::SharedDirector() {}

SharedDirector::~SharedDirector() {}

void keepSharedDirector(std::shared_ptr<SharedDirector>) {}

RefReceiver::RefReceiver() {}

RefReceiver::~RefReceiver() {}

void RefReceiver::retain() const noexcept {}

void RefReceiver::release() const noexcept {}

void RefReceiver::keepTarget(RuleTarget*) {}

int takeReservedElement(int) {
    return 0;
}

PlainVirtual::PlainVirtual() {}

PlainVirtual::~PlainVirtual() {}

int PlainVirtual::fire() {
    return 0;
}

PythonKeyword currentKeyword() {
    return PythonKeyword::None;
}

}  // namespace fixture
]==])

set(_entropy_admission_definitions [==[
namespace fixture {

template <typename T>
T Cell<T>::get() const {
    return value;
}

template <typename T>
int SpecBase<T>::specValue() const {
    return 0;
}

template <typename T>
Slot<T>::Slot() {}

template <typename T>
void Slot<T>::put(T) {}

template <typename T>
void Slot<T>::put(int) {}

template <typename T>
void Slot<T>::solo(T) {}

template struct Cell<int>;
template struct SpecBase<int>;
template class Slot<long>;
template class Slot<Color>;

int takeIntRef(int& value) {
    return value;
}

int& giveIntRef() {
    static int value = 0;
    return value;
}

int takeConstIntRef(const int& value) {
    return value;
}

const int& giveConstIntRef() {
    static const int value = 0;
    return value;
}

int takeIntPtr(int*) {
    return 0;
}

int* giveIntPtr() {
    return nullptr;
}

int takeIntPtrPtr(int**) {
    return 0;
}

int** giveIntPtrPtr() {
    return nullptr;
}

int takeColorRef(Color&) {
    return 0;
}

Color& giveColorRef() {
    static Color value = Color::Red;
    return value;
}

int takeConstColorRef(const Color&) {
    return 0;
}

const Color& giveConstColorRef() {
    static const Color value = Color::Red;
    return value;
}

int takeColorPtr(Color*) {
    return 0;
}

Color* giveColorPtr() {
    return nullptr;
}

int takeStringRef(std::string&) {
    return 0;
}

std::string& giveStringRef() {
    static std::string value;
    return value;
}

int takeConstStringRef(const std::string&) {
    return 0;
}

const std::string& giveConstStringRef() {
    static const std::string value;
    return value;
}

int takeStringPtr(std::string*) {
    return 0;
}

std::string* giveStringPtr() {
    return nullptr;
}

int takeInnerPtrPtr(Inner**) {
    return 0;
}

Inner** giveInnerPtrPtr() {
    return nullptr;
}

int takeCString(const char*) {
    return 0;
}

const char* giveCString() {
    return "";
}

int takeMutableCString(char*) {
    return 0;
}

char* giveMutableCString() {
    return nullptr;
}

int takeVoidPtr(void*) {
    return 0;
}

void* giveVoidPtr() {
    return nullptr;
}

Inner& giveInnerRef() {
    static Inner value;
    return value;
}

const Inner& giveConstInnerRef() {
    static Inner value;
    return value;
}

std::shared_ptr<Abstract> makeAbstract() {
    return nullptr;
}

std::shared_ptr<Held> makeHeld() {
    return std::make_shared<Held>();
}

std::vector<NoProxy> giveNoProxies() {
    return {};
}

int takeNoProxies(const std::vector<NoProxy>&) {
    return 0;
}

std::optional<NoProxy> giveNoProxyOptional() {
    return std::nullopt;
}

std::vector<Inner> giveInners() {
    return {};
}

AbstractOp makeAbstractOp() {
    return {};
}

IntOp makeIntOp() {
    return {};
}

ArrayFields::ArrayFields() {}

StringFields::StringFields() : title(""), names{"", ""} {}

SpecBase<int> makeSpecBase() {
    return {};
}

int SharedBase::baseValue() const {
    return 0;
}

std::shared_ptr<SharedBase> makeSharedBase() {
    return nullptr;
}

int PlainDerived::derivedValue() const {
    return 0;
}

Session::Session() {}

int Session::value() const {
    return stored;
}

int Session::pair(Session*, Session*) {
    return 0;
}

std::shared_ptr<Session> openSession() {
    return std::make_shared<Session>();
}

int touchUnnamed(Session*) {
    return 0;
}

int touchNamed(Session*) {
    return 0;
}

int Sized::size() {
    return 0;
}

int Sized::size() const {
    return 0;
}

int take(Inner*) {
    return 0;
}

int take(Inner&) {
    return 0;
}

int over(int) {
    return 0;
}

int over(long) {
    return 0;
}

int pick(int) {
    return 0;
}

int pick(Color) {
    return 0;
}

int wait(std::chrono::milliseconds) {
    return 0;
}

int wait(long long) {
    return 0;
}

int fill(Color) {
    return 0;
}

int fill(int, int) {
    return 0;
}

int Bag::property() const {
    return 0;
}

int lock(int) {
    return 0;
}

int property(int) {
    return 0;
}

event::event() {}

int useChecked(checked) {
    return 0;
}

Label::Label(const char*) {}

Label::Label(const std::string&) {}

Label::Label(int) {}

Label::Label(long) {}

readonly makeReadonly() {
    return {};
}

int defaults(int, unsigned int, float, bool, const std::string&, Inner*, Color, Inner) {
    return 0;
}

void deadWatch(std::function<void(const DeadEvent&)>) {}

int deadConsume(std::vector<DeadPayload*>) {
    return 0;
}

int deadMixed(const DeadMixed&, int**) {
    return 0;
}

int consumeLiveItem(const LiveItem&) {
    return 0;
}

}  // namespace fixture
]==])

# Value of one key on the compat entry of an array whose qualified name matches
function(_entropy_compat_value case array qualified key out_variable)
    file(READ "${WORK_DIR}/${case}/output/fixture.compat.json" compat)
    set(value "MISSING")
    string(JSON count LENGTH "${compat}" ${array})
    math(EXPR last "${count} - 1")

    foreach(index RANGE 0 ${last})
        string(JSON name GET "${compat}" ${array} ${index} qualified)

        if(name STREQUAL "${qualified}")
            string(JSON value ERROR_VARIABLE error GET "${compat}" ${array} ${index} ${key})

            if(NOT error STREQUAL "NOTFOUND")
                set(value "MISSING")
            endif()

            break()
        endif()
    endforeach()

    set(${out_variable} "${value}" PARENT_SCOPE)
endfunction()

# JSON type of the first parameter default of the described callable with this qualified name
function(_entropy_parameter_default_type case qualified out_variable)
    file(READ "${WORK_DIR}/${case}/output/fixture.description.json" description)
    set(type "MISSING")
    string(JSON count LENGTH "${description}" declarations)
    math(EXPR last "${count} - 1")

    foreach(index RANGE 0 ${last})
        string(JSON name ERROR_VARIABLE error GET "${description}" declarations ${index} qualified)

        if(NOT error STREQUAL "NOTFOUND")
            continue()
        endif()

        if(name STREQUAL "${qualified}")
            string(JSON type TYPE "${description}" declarations ${index} params 0 default value)
            break()
        endif()

        string(JSON method_count ERROR_VARIABLE error LENGTH "${description}" declarations ${index} methods)

        if(NOT error STREQUAL "NOTFOUND")
            continue()
        endif()

        math(EXPR last_method "${method_count} - 1")

        foreach(method_index RANGE 0 ${last_method})
            if(method_count EQUAL 0)
                break()
            endif()

            string(JSON method_name GET "${description}" declarations ${index} methods ${method_index} qualified)

            if(method_name STREQUAL "${qualified}")
                string(JSON type TYPE "${description}" declarations ${index} methods ${method_index} params 0 default value)
                set(${out_variable} "${type}" PARENT_SCOPE)
                return()
            endif()
        endforeach()
    endforeach()

    set(${out_variable} "${type}" PARENT_SCOPE)
endfunction()

_entropy_generate(swig --generate Swig)
if(NOT "${_entropy_result}" STREQUAL "0" OR
   NOT _entropy_log MATCHES "warning: fixture omits 'fixture::Unsupported::Unsupported'")
    message(FATAL_ERROR "CheckUnsupportedShapes: SWIG must report the omitted constructor\n${_entropy_log}")
endif()

_entropy_expect_complete_omissions(swig)

file(WRITE "${WORK_DIR}/concealed.rsp" "${_entropy_flags}\n-DFIXTURE_UNSUPPORTED_CONCEALED\n")
file(WRITE "${WORK_DIR}/floating.rsp" "${_entropy_flags}\n-DFIXTURE_UNSUPPORTED_FLOATING\n")
set(_entropy_response_file "${WORK_DIR}/concealed.rsp")

_entropy_generate(concealed --generate Swig)
if(NOT "${_entropy_result}" STREQUAL "0" OR NOT _entropy_log MATCHES "Concealed': nested and anonymous declaration scopes are unsupported")
    message(FATAL_ERROR "CheckUnsupportedShapes: SWIG must report the omitted anonymous declaration\n${_entropy_log}")
endif()

_entropy_expect_complete_omissions(concealed)

set(_entropy_response_file "${WORK_DIR}/floating.rsp")

_entropy_generate(reflect --generate Reflect)
_entropy_expect_floating(reflect)

# SWIG omits callables using an enum it cannot represent and fields that borrow string storage.
set(_entropy_response_file "${WORK_DIR}/parse.rsp")
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/SwigOmissions.h\n")
_entropy_generate(swig_omissions --generate Swig)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

_entropy_expect_complete_omissions(swig_omissions)

foreach(_entropy_omission IN ITEMS
        "omits 'fixture::getOmittedFlags': the result has no host representation: enum 'fixture::OmittedFlags' has no host enum"
        "omits 'fixture::setOmittedFlags': parameter 'flags' has no host representation: enum 'fixture::OmittedFlags' has no host enum"
        "omits 'fixture::getOmittedKind': the result has no host representation: enum 'fixture::OmittedEnumOwner::Kind' has no host enum"
        "omits 'fixture::OmittedStrings::label': the field borrows native storage and a field carries no lifetime"
        "omits 'fixture::OmittedStrings::name': the field has no host representation: pointer to a builtin"
        "omits 'fixture::OmittedOwner': only concrete class and struct definitions are supported"
        "omits 'fixture::NestedKeptOuter::Counted::child': native lifetime from 'return' to 'this' needs a SWIG lifetime policy"
        "omits 'fixture::LifetimeBase::keep': native lifetime from 'other' to 'this' needs a SWIG lifetime policy"
        "omits 'fixture::LifetimeDerived::keep': native lifetime from 'other' to 'this' needs a SWIG lifetime policy"
        "omits 'fixture::AnonymousNestedOwner::(anonymous Field inner)': anonymous record declarations are unsupported")
    string(FIND "${_entropy_log}" "${_entropy_omission}" _entropy_position)

    if(_entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions did not report \"${_entropy_omission}\"\n${_entropy_log}")
    endif()
endforeach()

# Borrowed results and fields, unsupported element types, and ambiguous nullable pointers are reported, not bound.
foreach(_entropy_omission IN ITEMS
        "omits 'fixture::BorrowedOwner::targetRef': borrowed result needs a native lifetime from 'return' to its owner"
        "omits 'fixture::BorrowedOwner::targetPtr': borrowed result needs a native lifetime from 'return' to its owner"
        "omits 'fixture::BorrowedOwner::shared': borrowed result needs a native lifetime from 'return' to its owner"
        "omits 'fixture::BorrowedOwner::targetPtrRef': the result has no host representation: indirection to a pointer"
        "omits 'fixture::BorrowedOwner::targetSlot': the result has no host representation: indirection to a pointer"
        "omits 'fixture::borrowedFree': borrowed result needs a native lifetime from 'return' to its owner"
        "omits 'fixture::BorrowedFields::target': the field borrows native storage and a field carries no lifetime"
        "omits 'fixture::BorrowedFields::ints': the field borrows native storage and a field carries no lifetime"
        "omits 'fixture::HeldFieldBox::held': the field borrows native storage and a field carries no lifetime"
        "omits 'fixture::getElementUniques': the result has no host representation: "
        "omits 'fixture::getElementNoDefaults': the result has no host representation: "
        "omits 'fixture::getElementWide': the result has no host representation: ")
    string(FIND "${_entropy_log}" "${_entropy_omission}" _entropy_position)

    if(_entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions did not report \"${_entropy_omission}\"\n${_entropy_log}")
    endif()
endforeach()

# Pointers to builtins and array fields omit through the admission rule's own parts.
foreach(_entropy_pattern IN ITEMS
        "omits 'fixture::BorrowedFields::bytes': the field has no host representation: (pointer to a builtin|indirection to a value type)"
        "omits 'fixture::ElementArrays::noDefaults': field type cannot be copied into a host object"
        "omits 'fixture::ElementArrays::noCopies': field type cannot be copied into a host object"
        "omits 'fixture::ElementArrays::samples': the field has no host representation: (array element has no host representation|builtin type 'long double')"
        "omits 'fixture::ElementArrays::name': the field has no host representation: (array element has no host representation|builtin type 'wchar_t')"
        "omits 'fixture::ElementArrays::slots': the field has no host representation: array element has no host representation"
        "omits 'fixture::ElementArrays::hooks': the field has no host representation: (array element has no host representation|callback outside a parameter)"
        "omits 'fixture::ElementArrays::flags': the field has no host representation: (array element has no host representation|volatile or restrict qualification)")
    if(NOT _entropy_log MATCHES "${_entropy_pattern}")
        message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions did not report a match for \"${_entropy_pattern}\"\n${_entropy_log}")
    endif()
endforeach()

# The published compat record lists every omission once, ordered by id then reason.
file(READ "${WORK_DIR}/swig_omissions/output/fixture.compat.json" _entropy_compat)
string(JSON _entropy_omission_count LENGTH "${_entropy_compat}" omissions)
if(_entropy_omission_count LESS 2)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions compat lists ${_entropy_omission_count} omissions")
endif()

set(_entropy_previous_id "")
set(_entropy_previous_reason "")
set(_entropy_listed_ids "")
math(EXPR _entropy_omission_last "${_entropy_omission_count} - 1")
foreach(_entropy_index RANGE 0 ${_entropy_omission_last})
    string(JSON _entropy_omission_id GET "${_entropy_compat}" omissions ${_entropy_index} id)
    string(JSON _entropy_omission_reason GET "${_entropy_compat}" omissions ${_entropy_index} reason)
    if(_entropy_omission_id STRLESS _entropy_previous_id
       OR (_entropy_omission_id STREQUAL _entropy_previous_id AND NOT _entropy_omission_reason STRGREATER _entropy_previous_reason))
        message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions compat entry ${_entropy_index} '${_entropy_omission_id}' is duplicated or out of order")
    endif()
    set(_entropy_previous_id "${_entropy_omission_id}")
    set(_entropy_previous_reason "${_entropy_omission_reason}")
    list(APPEND _entropy_listed_ids "${_entropy_omission_id}|${_entropy_omission_reason}")
endforeach()

foreach(_entropy_listed IN ITEMS
        "field:fixture::BorrowedFields::target|the field borrows native storage and a field carries no lifetime"
        "method:fixture::BorrowedOwner::targetRef()|borrowed result needs a native lifetime from 'return' to its owner")
    if(NOT _entropy_listed IN_LIST _entropy_listed_ids)
        message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions compat lacks \"${_entropy_listed}\"")
    endif()
endforeach()

# Only a run that published the SWIG module contributes the array.
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/Callable.h\n")
_entropy_generate(swig_skipped --generate Reflect)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: Reflect-only generation expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

file(READ "${WORK_DIR}/swig_skipped/output/fixture.compat.json" _entropy_skipped_compat)
string(JSON _entropy_skipped_type ERROR_VARIABLE _entropy_skipped_error TYPE "${_entropy_skipped_compat}" omissions)
if(_entropy_skipped_type STREQUAL "ARRAY")
    message(SEND_ERROR "CheckUnsupportedShapes: a run without the SWIG module recorded omissions in compat")
endif()

file(READ "${WORK_DIR}/swig_omissions/output/fixture.i" _entropy_interface)
string(FIND "${_entropy_interface}" "%feature(\"director\") fixture::DirectorUnsupportedVirtual;" _entropy_position)
if(NOT _entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions made a director of a class with an unsupported non-pure virtual result\n${_entropy_log}")
endif()
string(FIND "${_entropy_interface}" "%feature(\"director\") fixture::DirectorScalarVirtual;" _entropy_position)
if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions did not make a director of a class with a supported non-pure virtual result\n${_entropy_log}")
endif()
string(FIND "${_entropy_interface}" "VOLARY_DIRECTOR_SCALAR(double)" _entropy_position)
if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions emitted no catch typemap for a non-pure virtual result\n${_entropy_log}")
endif()

foreach(_entropy_bound IN ITEMS
        "omits 'fixture::BorrowedOwner::keptRef'"
        "omits 'fixture::BorrowedOwner::identifier'"
        "omits 'fixture::getElementInts'"
        "omits 'fixture::HeldFieldBox::count'"
        "omits 'fixture::ElementArrays::plain'"
        "omits 'fixture::ElementArrays::pointees'"
        "omits 'fixture::unnamedNullable'")
    string(FIND "${_entropy_log}" "${_entropy_bound}" _entropy_position)

    if(NOT _entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: SwigOmissions reported \"${_entropy_bound}\" for a shape that must bind\n${_entropy_log}")
    endif()
endforeach()

# Container, renamed and template names share the SWIG name registry.
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/SwigNameClashes.h\n")
_entropy_generate(swig_name_clashes --generate Swig)
if(NOT "${_entropy_result}" STREQUAL "1")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigNameClashes expected rejection exit 1, got ${_entropy_result}\n${_entropy_log}")
endif()

foreach(_entropy_clash IN ITEMS
        "C# name 'ABVector' of a generated type conflicts with 'ABVector' of a generated type"
        "array name 'ABC2Array' for .*AB::C.* conflicts with .*A::BC"
        "C# name 'FloatVector' of a generated type conflicts with 'FloatVector' of 'fixture::FloatVector'"
        "C# name 'OuterInner' of a generated type conflicts with 'OuterInner' of 'fixture::OuterInner'"
        "C# name 'BoxInt' of a generated type conflicts with 'BoxInt' of 'fixture::BoxInt'"
        "C name 'asNode' of a generated member conflicts with 'asNode' of 'fixture::NodeDerived::asNode'"
        "C name 'Low' of a generated type conflicts with 'Low' of a generated type"
        "C name 'High' of a generated type conflicts with 'High' of a generated type"
        "C name 'Box_size' of a generated type conflicts with 'Box_size' of 'fixture::Box_size'")
    if(NOT _entropy_log MATCHES "SwigNameClashes\\.h:[0-9]+: error: SWIG ${_entropy_clash}")
        message(SEND_ERROR "CheckUnsupportedShapes: SwigNameClashes did not report \"${_entropy_clash}\"\n${_entropy_log}")
    endif()
endforeach()

if(_entropy_log MATCHES "name 'Box' of 'shipping::Box'")
    message(SEND_ERROR "CheckUnsupportedShapes: a class template claimed a host type name\n${_entropy_log}")
endif()

# Shapes the SWIG module cannot carry into a host language are reported per declaration, never emitted broken.
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/SwigRules.h\n")
_entropy_generate(swig_rules --generate Swig)

if(NOT "${_entropy_result}" STREQUAL "0" OR _entropy_log MATCHES "type_error")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules expected exit 0 without a JSON type error, got ${_entropy_result}\n${_entropy_log}")
endif()

foreach(_entropy_omission IN ITEMS
        "omits 'fixture::makeMoveOnly': result type cannot be copied into a host object"
        "omits 'fixture::MoveOnlyField::inner': field type cannot be copied into a host object"
        "omits 'fixture::takeIntPointer': parameter 'value' has no host representation: indirection to a value type"
        "omits 'fixture::returnIntPointer': the result has no host representation: indirection to a value type"
        "omits 'fixture::PinnedOwner::pinned': a const result of a type with mutable members has no const SWIG proxy"
        "omits 'fixture::RefReceiver::keepTarget': a reference-counted receiver can outlive its host proxy"
        "omits 'fixture::takeReservedElement': parameter name is reserved for generated SWIG helpers")
    string(FIND "${_entropy_log}" "${_entropy_omission}" _entropy_position)

    if(_entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: SwigRules did not report \"${_entropy_omission}\"\n${_entropy_log}")
    endif()
endforeach()

if(_entropy_log MATCHES "omits 'fixture::keepSharedDirector'")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules omitted the shared pointer parameter of a class with a virtual destructor\n${_entropy_log}")
endif()

_entropy_expect_complete_omissions(swig_rules)

file(READ "${WORK_DIR}/swig_rules/output/fixture.i" _entropy_rules_interface)
string(FIND "${_entropy_rules_interface}" "void keepSharedDirector(std::shared_ptr<fixture::SharedDirector> director);" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules did not bind the shared pointer parameter of a class with a virtual destructor")
endif()
string(FIND "${_entropy_rules_interface}" "%feature(\"director\") fixture::PlainVirtual;" _entropy_position)

if(NOT _entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules made a director of a class without a virtual destructor")
endif()

string(FIND "${_entropy_rules_interface}" "%feature(\"director\") fixture::SharedDirector;" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules did not make a director of a class with a virtual destructor")
endif()

string(FIND "${_entropy_rules_interface}" "struct ChainDerived : public ::fixture::EmptyProvider, public ::fixture::ChainMiddle {" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules did not keep the base that inherits a marked surface for C#")
endif()

string(FIND "${_entropy_rules_interface}" "%interface_impl(fixture::EmptyProvider);" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules did not make the stateless base an interface")
endif()

string(FIND "${_entropy_rules_interface}" "%rename(\"_None\") fixture::PythonKeyword::None;" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules did not rename the Python keyword enumerator")
endif()

set(_entropy_rules_output "${WORK_DIR}/swig_rules/output")
_entropy_build_swig_case(swig_rules SwigRules "${_entropy_rules_definitions}")

# A registered alias field has by-value host typemaps; an owned-copy accessor cannot be built on them.
string(FIND "${_entropy_rules_interface}" "std::chrono::milliseconds), timeout)" _entropy_position)

if(NOT _entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules emitted an owned-field accessor for a chrono field")
endif()

foreach(_entropy_file IN LISTS _entropy_swig_csharp)
    file(READ "${_entropy_file}" _entropy_rules_csharp)
    string(FIND "${_entropy_rules_csharp}" "SWIGTYPE_p_std__chrono__milliseconds" _entropy_position)

    if(NOT _entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: the C# proxy of a chrono field uses an opaque pointer type")
    endif()
endforeach()

# Every omission names the targets it applies to; a dropped C# base applies to C# alone.
file(READ "${_entropy_rules_output}/fixture.compat.json" _entropy_rules_compat)
string(JSON _entropy_rules_count LENGTH "${_entropy_rules_compat}" omissions)
set(_entropy_field_omission_seen FALSE)
math(EXPR _entropy_rules_last "${_entropy_rules_count} - 1")

foreach(_entropy_index RANGE 0 ${_entropy_rules_last})
    string(JSON _entropy_target_count ERROR_VARIABLE _entropy_target_error
        LENGTH "${_entropy_rules_compat}" omissions ${_entropy_index} targets)
    string(JSON _entropy_rules_id GET "${_entropy_rules_compat}" omissions ${_entropy_index} id)
    string(JSON _entropy_rules_reason GET "${_entropy_rules_compat}" omissions ${_entropy_index} reason)

    if(NOT _entropy_target_error STREQUAL "NOTFOUND")
        message(SEND_ERROR "CheckUnsupportedShapes: SwigRules omission '${_entropy_rules_id}' lists no targets")
        continue()
    endif()

    if(_entropy_rules_reason MATCHES "base 'fixture::BaseB' is dropped")
        message(SEND_ERROR "CheckUnsupportedShapes: SwigRules compat records a base drop for the interface-eligible BaseB")
    endif()

    if(_entropy_rules_id STREQUAL "field:fixture::MoveOnlyField::inner")
        string(JSON _entropy_first_target GET "${_entropy_rules_compat}" omissions ${_entropy_index} targets 0)
        string(JSON _entropy_last_target GET "${_entropy_rules_compat}" omissions ${_entropy_index} targets 2)

        if(NOT _entropy_target_count EQUAL 3 OR NOT _entropy_first_target STREQUAL "c" OR NOT _entropy_last_target STREQUAL "python")
            message(SEND_ERROR "CheckUnsupportedShapes: an omission for every target must list c, csharp and python")
        endif()

        set(_entropy_field_omission_seen TRUE)
    endif()
endforeach()

string(FIND "${_entropy_rules_interface}" "%interface_impl(fixture::BaseB);" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules interface lacks %interface_impl(fixture::BaseB);")
endif()

if(NOT _entropy_field_omission_seen)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigRules compat lacks the non-copyable field omission")
endif()

# Names the generated host proxy owns, and names the generated accessors would collide with, are errors.
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/SwigReservedNames.h\n")
_entropy_generate(swig_reserved_names --generate Swig)

if(NOT "${_entropy_result}" STREQUAL "1")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigReservedNames expected rejection exit 1, got ${_entropy_result}\n${_entropy_log}")
endif()

foreach(_entropy_reserved IN ITEMS
        "SWIG C# name 'Dispose' of 'fixture::ReservedMember::Dispose' is reserved for the generated host proxy"
        "SWIG C name 'count_get' of 'count' conflicts with 'count_get' of 'fixture::ReservedMember::count_get'")
    string(FIND "${_entropy_log}" "${_entropy_reserved}" _entropy_position)

    if(_entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: SwigReservedNames did not report \"${_entropy_reserved}\"\n${_entropy_log}")
    endif()
endforeach()

# Lifetime methods of the wrong shape and half-declared Retain and Release pairs are errors, never silent drops.
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_bind_dir}/SwigLifetimeShapes.h\n")
_entropy_generate(swig_lifetime_shapes --generate Swig)

if(NOT "${_entropy_result}" STREQUAL "1")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigLifetimeShapes expected rejection exit 1, got ${_entropy_result}\n${_entropy_log}")
endif()

string(REGEX MATCHALL "SwigLifetimeShapes\\.h:[0-9]+: error: SWIG lifetime method '[^']*' must be public, take no parameters, return void and be noexcept"
    _entropy_shape_errors "${_entropy_log}")
list(LENGTH _entropy_shape_errors _entropy_shape_count)

if(NOT _entropy_shape_count EQUAL 3)
    message(SEND_ERROR "CheckUnsupportedShapes: SwigLifetimeShapes expected three malformed lifetime methods, got ${_entropy_shape_count}\n${_entropy_log}")
endif()

foreach(_entropy_pairing IN ITEMS
        "error: '[^']*' marks a [Rr]etain method without a [Rr]elease method"
        "error: '[^']*' marks a [Rr]elease method without a [Rr]etain method")
    if(NOT _entropy_log MATCHES "${_entropy_pairing}")
        message(SEND_ERROR "CheckUnsupportedShapes: SwigLifetimeShapes did not match '${_entropy_pairing}'\n${_entropy_log}")
    endif()
endforeach()

if(_entropy_log MATCHES "error:[^\n]*ValidLifetime")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigLifetimeShapes rejected the well-formed ValidLifetime pair\n${_entropy_log}")
endif()

if(_entropy_log MATCHES "error:[^\n]*Inherited(Base|Release)")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigLifetimeShapes rejected an inherited Retain and Release pair\n${_entropy_log}")
endif()

if(NOT _entropy_log MATCHES "SwigLifetimeShapes\\.h:[0-9]+: warning:" OR
   NOT _entropy_log MATCHES "omits 'fixture::InvalidStoreMode::keep': native lifetime store mode" OR
   NOT _entropy_log MATCHES "must be 'append' or 'replace'")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigLifetimeShapes did not diagnose the invalid store mode\n${_entropy_log}")
endif()

# One admission rule omits every shape without a host representation in every target and clears SWIG with warnings as errors.
_entropy_generate_variant(swig_admission SwigAdmission Swig)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigAdmission expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

_entropy_expect_complete_omissions(swig_admission)

_entropy_build_swig_case(swig_admission SwigAdmission "${_entropy_admission_definitions}")
set(_entropy_admission_csharp_files ${_entropy_swig_csharp})

foreach(_entropy_reason IN ITEMS
        "has no host representation: indirection to a value type"
        "has no host representation: indirection to a pointer"
        "has no host representation: pointer to a builtin"
        "has no host representation: container element has no host representation"
        "has no host representation: array element has no host representation"
        "base '.*' has no host proxy.+the base is dropped")
    _entropy_expect_omission(swig_admission ".+" "${_entropy_reason}" "c,csharp,python")
endforeach()

# A specialization base is instantiated after its derived record: the base is dropped and its record is no omission of its own.
_entropy_expect_omission(swig_admission "record:fixture::SpecDerived$" "base '.*SpecBase.*' has no host proxy.+the base is dropped" "c,csharp,python")
_entropy_matching_omission_ids(swig_admission "SpecBase" "only concrete class and struct definitions are supported" "c,csharp,python" _entropy_spec_base_omissions)

if(NOT "${_entropy_spec_base_omissions}" STREQUAL "")
    message(SEND_ERROR "CheckUnsupportedShapes: the SwigAdmission compat omits the bound SpecBase specialization: ${_entropy_spec_base_omissions}")
endif()

# A shared pointer to an abstract class crosses as the class proxy, alone and inside an instance, and a shared base binds.
_entropy_matching_omission_ids(swig_admission "Abstract|PlainDerived" "shared" "c,csharp,python" _entropy_shared_omissions)

if(NOT "${_entropy_shared_omissions}" STREQUAL "")
    message(SEND_ERROR "CheckUnsupportedShapes: the SwigAdmission compat omits a shared pointer shape that binds: ${_entropy_shared_omissions}")
endif()

# A const char* field borrows native storage and a field carries no lifetime, alone or as an array element.
_entropy_expect_omission(swig_admission "::StringFields::title$" "the field borrows native storage and a field carries no lifetime" "c,csharp,python")
_entropy_expect_omission(swig_admission "::StringFields::names$" "has no host representation: array element has no host representation" "c,csharp,python")

# Overloads a host cannot tell apart keep the first declaration and record the later ones per host.
_entropy_expect_omission(swig_admission "::size\\(" "^C# and Python cannot distinguish this overload from" "csharp,python")
_entropy_expect_omission(swig_admission "::take\\(" "^C# and Python cannot distinguish this overload from" "csharp,python")
_entropy_expect_omission(swig_admission "::pick\\(" "^Python cannot distinguish this overload from" "python")
_entropy_expect_omission(swig_admission "::wait\\(" "^C# and Python cannot distinguish this overload from" "csharp,python")
_entropy_expect_omission(swig_admission "::fill\\(" "cannot distinguish the default-argument form of this overload from .+ its defaults are dropped" "csharp,python")

# Overloads of a template pattern that meet in one instance are ignored in that instance for those hosts only.
_entropy_expect_omission(swig_admission "::Slot<.*Color.*>::put\\(" "^Python cannot distinguish this overload from" "python")

if(WIN32)
    _entropy_expect_omission(swig_admission "::Slot<long>::put\\(" "^C# cannot distinguish this overload from" "csharp")
endif()

_entropy_expect_omission(swig_admission "::Label::Label\\(lvalue_reference" "^C# and Python cannot distinguish this overload from" "csharp,python")

if(WIN32)
    _entropy_expect_omission(swig_admission "::Label::Label\\(long\\)" "^C# cannot distinguish this overload from" "csharp")
endif()

file(READ "${WORK_DIR}/swig_admission/output/fixture.i" _entropy_admission_interface)

foreach(_entropy_text IN ITEMS
        "arg0"
        "%ignore "
        "%attribute_custom("
        "std::array<"
        "_from"
        "event_"
        "_property")
    string(FIND "${_entropy_admission_interface}" "${_entropy_text}" _entropy_position)

    if(_entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: the SwigAdmission interface lacks \"${_entropy_text}\"")
    endif()
endforeach()

# Unmarked types reached only through omitted callables get no proxy; a type a bound callable reaches keeps its proxy.
foreach(_entropy_text IN ITEMS "DeadKind" "DeadEvent" "DeadPayload" "DeadMixed")
    string(FIND "${_entropy_admission_interface}" "${_entropy_text}" _entropy_position)

    if(NOT _entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: the SwigAdmission interface binds ${_entropy_text}, which only omitted callables reach")
    endif()
endforeach()

string(FIND "${_entropy_admission_interface}" "struct LiveItem" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: the SwigAdmission interface lacks LiveItem, which a bound callable reaches")
endif()

set(_entropy_opaque_classes "")

foreach(_entropy_file IN LISTS _entropy_admission_csharp_files)
    file(READ "${_entropy_file}" _entropy_text)
    string(REGEX MATCHALL "class SWIGTYPE_p_[A-Za-z0-9_]+" _entropy_found "${_entropy_text}")
    list(APPEND _entropy_opaque_classes ${_entropy_found})
endforeach()

list(REMOVE_ITEM _entropy_opaque_classes "class SWIGTYPE_p_void")

if(NOT "${_entropy_opaque_classes}" STREQUAL "")
    message(SEND_ERROR "CheckUnsupportedShapes: the SwigAdmission C# output declares opaque pointer classes: ${_entropy_opaque_classes}")
endif()

# The Bytes interface clears SWIG with warnings as errors in every host, including C# for std::byte.
_entropy_generate_variant(swig_bytes Bytes Swig)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: Bytes expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

_entropy_expect_complete_omissions(swig_bytes)

_entropy_build_swig_case(swig_bytes Bytes "")

# C# maps a 64-bit long to its 64-bit types only where the target's long is 64 bits wide.
_entropy_generate_variant(long_lp64 SwigLongWidth Swig --target=x86_64-unknown-linux-gnu)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigLongWidth for LP64 expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

file(READ "${WORK_DIR}/long_lp64/output/fixture.i" _entropy_long_interface)
string(FIND "${_entropy_long_interface}" "%apply long long { long };" _entropy_position)

if(_entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: the LP64 SwigLongWidth interface lacks the C# long mapping")
endif()

_entropy_generate_variant(long_llp64 SwigLongWidth Swig --target=x86_64-pc-windows-msvc)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: SwigLongWidth for Windows expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

file(READ "${WORK_DIR}/long_llp64/output/fixture.i" _entropy_long_interface)
string(FIND "${_entropy_long_interface}" "%apply long long { long };" _entropy_position)

if(NOT _entropy_position LESS 0)
    message(SEND_ERROR "CheckUnsupportedShapes: the Windows SwigLongWidth interface maps long to long long")
endif()

# Requires a rejection naming the diagnostic at a header location
function(_entropy_expect_located_error case header generator define pattern)
    _entropy_generate_variant(${case} ${header} ${generator} "${define}")

    if(NOT "${_entropy_result}" STREQUAL "1")
        message(SEND_ERROR "CheckUnsupportedShapes: the ${case} case expected rejection exit 1, got ${_entropy_result}\n${_entropy_log}")
    endif()

    if(NOT _entropy_log MATCHES "${header}\\.h:[0-9]+: error: ${pattern}")
        message(SEND_ERROR "CheckUnsupportedShapes: the ${case} case did not report a located error matching '${pattern}'\n${_entropy_log}")
    endif()
endfunction()

# Virtual signature keys of the compat record with this qualified name
function(_entropy_compat_virtual_keys case qualified out_variable)
    file(READ "${WORK_DIR}/${case}/output/fixture.compat.json" compat)
    set(keys "MISSING")
    string(JSON count LENGTH "${compat}" records)
    math(EXPR last "${count} - 1")

    foreach(index RANGE 0 ${last})
        string(JSON name GET "${compat}" records ${index} qualified)

        if(name STREQUAL "${qualified}")
            set(keys "")
            string(JSON virtual_count LENGTH "${compat}" records ${index} virtuals)

            if(virtual_count GREATER 0)
                math(EXPR virtual_last "${virtual_count} - 1")

                foreach(virtual_index RANGE 0 ${virtual_last})
                    string(JSON key GET "${compat}" records ${index} virtuals ${virtual_index} signature_key)
                    list(APPEND keys "${key}")
                endforeach()
            endif()

            break()
        endif()
    endforeach()

    set(${out_variable} "${keys}" PARENT_SCOPE)
endfunction()

# Values the source does not define are null with a note; defined shifts keep their values.
_entropy_generate_variant(edge_base MetadataEdges Reflect)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: MetadataEdges expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

foreach(_entropy_qualified IN ITEMS fixture::definedNegativeShift fixture::definedUnsignedShift)
    _entropy_parameter_default_type(edge_base ${_entropy_qualified} _entropy_type)

    if(NOT _entropy_type STREQUAL "OBJECT")
        message(SEND_ERROR "CheckUnsupportedShapes: the default of ${_entropy_qualified} must keep its value, got ${_entropy_type}")
    endif()
endforeach()

# A virtual destructor is part of a record's compat virtuals; a plain one is not.
_entropy_compat_virtual_keys(edge_base fixture::VirtualDestructor _entropy_virtual_keys)

if(NOT "${_entropy_virtual_keys}" STREQUAL "~VirtualDestructor()")
    message(SEND_ERROR "CheckUnsupportedShapes: the virtual destructor must be the only virtual of VirtualDestructor, got '${_entropy_virtual_keys}'")
endif()

_entropy_compat_virtual_keys(edge_base fixture::PlainDestructor _entropy_virtual_keys)

if(NOT "${_entropy_virtual_keys}" STREQUAL "")
    message(SEND_ERROR "CheckUnsupportedShapes: PlainDestructor must list no virtuals, got '${_entropy_virtual_keys}'")
endif()

# An inline namespace rename keeps the lookup name and type id and changes the declaration identity.
_entropy_generate_variant(edge_inline_v2 MetadataEdges Reflect -DFIXTURE_EDGE_INLINE_V2)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: MetadataEdges with the second inline namespace expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

_entropy_compat_value(edge_base records fixture::Versioned id _entropy_first_id)
_entropy_compat_value(edge_inline_v2 records fixture::Versioned id _entropy_second_id)

if("${_entropy_first_id}" STREQUAL "MISSING" OR NOT "${_entropy_first_id}" STREQUAL "${_entropy_second_id}")
    message(SEND_ERROR "CheckUnsupportedShapes: an inline namespace rename changed the record id (${_entropy_first_id}, ${_entropy_second_id})")
endif()

foreach(_entropy_case IN ITEMS edge_base edge_inline_v2)
    file(READ "${WORK_DIR}/${_entropy_case}/output/fixture.reflect.cpp" _entropy_reflect_source)
    string(FIND "${_entropy_reflect_source}" "0x${_entropy_first_id}ull" _entropy_position)

    if(_entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: the ${_entropy_case} reflection table lacks the lookup-name type id ${_entropy_first_id}")
    endif()
endforeach()

foreach(_entropy_entry IN ITEMS records|fixture::Versioned functions|fixture::versionedCall)
    string(REPLACE "|" ";" _entropy_entry_parts "${_entropy_entry}")
    list(GET _entropy_entry_parts 0 _entropy_array)
    list(GET _entropy_entry_parts 1 _entropy_name)
    _entropy_compat_value(edge_base ${_entropy_array} ${_entropy_name} declaration _entropy_first_declaration)
    _entropy_compat_value(edge_inline_v2 ${_entropy_array} ${_entropy_name} declaration _entropy_second_declaration)

    if("${_entropy_first_declaration}" STREQUAL "MISSING" OR "${_entropy_first_declaration}" STREQUAL "${_entropy_second_declaration}")
        message(SEND_ERROR "CheckUnsupportedShapes: ${_entropy_name} must carry a declaration identity that an inline namespace rename changes (${_entropy_first_declaration}, ${_entropy_second_declaration})")
    endif()
endforeach()

# Typed annotation arguments keep their kinds and byte lengths.
_entropy_generate_variant(edge_arguments MetadataEdges Reflect -DFIXTURE_EDGE_ARGUMENTS)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: MetadataEdges with typed arguments expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

file(READ "${WORK_DIR}/edge_arguments/output/fixture.reflect.cpp" _entropy_reflect_source)

foreach(_entropy_argument IN ITEMS
        [[ReflectedArgumentKind::String, "a\000b", 3}]]
        [[ReflectedArgumentKind::String, "", 0}]]
        [[ReflectedArgumentKind::Null, "", 0}]]
        [[ReflectedArgumentKind::Unsigned, "3", 1}]]
        [[ReflectedArgumentKind::String, "3", 1}]]
        [[ReflectedArgumentKind::Float, "]])
    string(FIND "${_entropy_reflect_source}" "${_entropy_argument}" _entropy_position)

    if(_entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: the reflection table lacks the argument text ${_entropy_argument}")
    endif()
endforeach()

# A default that depends on where it is evaluated, or spells a host path, is null with a note.
_entropy_generate_variant(edge_location MetadataEdges Reflect -DFIXTURE_EDGE_SOURCE_LOCATION)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: a source_location default expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

if(NOT _entropy_log MATCHES "constant value depends on where it is evaluated, so its value is null")
    message(SEND_ERROR "CheckUnsupportedShapes: a source_location default produced no note\n${_entropy_log}")
endif()

_entropy_parameter_default_type(edge_location fixture::locationDefault _entropy_type)

if(NOT _entropy_type STREQUAL "NULL")
    message(SEND_ERROR "CheckUnsupportedShapes: a source_location default must be null, got ${_entropy_type}")
endif()

_entropy_generate_variant(edge_function MetadataEdges Reflect -DFIXTURE_EDGE_FUNC)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: a __func__ default expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

if(NOT _entropy_log MATCHES "constant value depends on where it is evaluated, so its value is null")
    message(SEND_ERROR "CheckUnsupportedShapes: a __func__ default produced no note\n${_entropy_log}")
endif()

_entropy_parameter_default_type(edge_function fixture::FunctionNamed::name _entropy_type)

if(NOT _entropy_type STREQUAL "NULL")
    message(SEND_ERROR "CheckUnsupportedShapes: a __func__ default must be null, got ${_entropy_type}")
endif()

_entropy_generate_variant(edge_file MetadataEdges Reflect -DFIXTURE_EDGE_FILE)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: a __FILE__ default expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

if(NOT _entropy_log MATCHES "constant value spells the host path of a source file, so its value is null")
    message(SEND_ERROR "CheckUnsupportedShapes: a __FILE__ default produced no note\n${_entropy_log}")
endif()

_entropy_parameter_default_type(edge_file fixture::fileDefault _entropy_type)

if(NOT _entropy_type STREQUAL "NULL")
    message(SEND_ERROR "CheckUnsupportedShapes: a __FILE__ default must be null, got ${_entropy_type}")
endif()

file(READ "${WORK_DIR}/edge_file/output/fixture.description.json" _entropy_file_description)

foreach(_entropy_host_path IN ITEMS [[Tests/Reflect/Bind]] [[Tests\\Reflect\\Bind]])
    string(FIND "${_entropy_file_description}" "${_entropy_host_path}" _entropy_position)

    if(NOT _entropy_position LESS 0)
        message(SEND_ERROR "CheckUnsupportedShapes: the __FILE__ description contains the host path text ${_entropy_host_path}")
    endif()
endforeach()

# A 32-bit long makes 1L << 40 undefined; the other undefined defaults are undefined on every target.
_entropy_generate_variant(edge_undefined MetadataEdges Reflect --target=x86_64-pc-windows-msvc -DFIXTURE_EDGE_UNDEFINED)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: undefined defaults expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

string(REGEX MATCHALL "constant expression has undefined behavior, so its value is null" _entropy_notes "${_entropy_log}")
list(LENGTH _entropy_notes _entropy_note_count)

if(NOT _entropy_note_count EQUAL 3)
    message(SEND_ERROR "CheckUnsupportedShapes: expected three undefined behavior notes, got ${_entropy_note_count}\n${_entropy_log}")
endif()

foreach(_entropy_qualified IN ITEMS fixture::overflowDefault fixture::shiftDefault fixture::convertDefault)
    _entropy_parameter_default_type(edge_undefined ${_entropy_qualified} _entropy_type)

    if(NOT _entropy_type STREQUAL "NULL")
        message(SEND_ERROR "CheckUnsupportedShapes: the undefined default of ${_entropy_qualified} must be null, got ${_entropy_type}")
    endif()
endforeach()

foreach(_entropy_qualified IN ITEMS fixture::definedNegativeShift fixture::definedUnsignedShift)
    _entropy_parameter_default_type(edge_undefined ${_entropy_qualified} _entropy_type)

    if(NOT _entropy_type STREQUAL "OBJECT")
        message(SEND_ERROR "CheckUnsupportedShapes: the defined default of ${_entropy_qualified} must keep its value beside undefined ones, got ${_entropy_type}")
    endif()
endforeach()

# Reflection fields the table cannot carry are located errors.
_entropy_expect_located_error(edge_flexible MetadataEdges Reflect -DFIXTURE_EDGE_FLEXIBLE
    "reflection table field '[^']*items' is a flexible array member")
_entropy_expect_located_error(edge_anonymous MetadataEdges Reflect -DFIXTURE_EDGE_ANONYMOUS
    "reflection table field '[^']*shape' has an anonymous type")
_entropy_expect_located_error(edge_unnamed MetadataEdges Reflect -DFIXTURE_EDGE_UNNAMED_BITFIELD
    "reflection table field 'fixture::Padded::\\(unnamed\\)' must be named")

# A constructor that keeps only its default for an unsupported parameter is omitted once per constructor.
_entropy_generate_variant(edge_unique MetadataEdges Swig -DFIXTURE_EDGE_UNIQUE)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckUnsupportedShapes: MetadataEdges with unsupported defaulted parameters expected exit 0, got ${_entropy_result}\n${_entropy_log}")
endif()

_entropy_expect_complete_omissions(edge_unique)
_entropy_matching_omission_ids(edge_unique ".+" "parameter 'hidden' has no host representation and is bound only through its default" "c,csharp,python" _entropy_unique_ids)
list(LENGTH _entropy_unique_ids _entropy_unique_count)
list(REMOVE_DUPLICATES _entropy_unique_ids)
list(LENGTH _entropy_unique_ids _entropy_distinct_count)

if(NOT _entropy_unique_count EQUAL 3 OR NOT _entropy_distinct_count EQUAL 3)
    message(SEND_ERROR "CheckUnsupportedShapes: expected three distinct constructor omissions, got ${_entropy_unique_count} with ${_entropy_distinct_count} distinct ids\n${_entropy_log}")
endif()

# Use-site annotations name this, return or a parameter, and a nullable site is a pointer.
_entropy_generate_variant(sites_valid AnnotationSites Swig)

if(NOT "${_entropy_result}" STREQUAL "0" OR _entropy_log MATCHES "error:|unclaimed operand|annotation '")
    message(SEND_ERROR "CheckUnsupportedShapes: the valid use-site annotations must produce no diagnostic, got ${_entropy_result}\n${_entropy_log}")
endif()

_entropy_expect_located_error(sites_nullable_name AnnotationSites Swig -DFIXTURE_SITES_NULLABLE_NAME
    "annotation 'nullable' on '[^']*' operand 2 names 'missing', which is not 'this', 'return' or a parameter of 'fixture::nullableNamesNothing'")
_entropy_expect_located_error(sites_lifetime_first AnnotationSites Swig -DFIXTURE_SITES_LIFETIME_FIRST
    "annotation 'lifetime' on '[^']*' operand 2 names 'missing', which is not 'this', 'return' or a parameter of 'fixture::lifetimeFirstNamesNothing'")
_entropy_expect_located_error(sites_lifetime_second AnnotationSites Swig -DFIXTURE_SITES_LIFETIME_SECOND
    "annotation 'lifetime' on '[^']*' operand 3 names 'missing', which is not 'this', 'return' or a parameter of 'fixture::lifetimeSecondNamesNothing'")
_entropy_expect_located_error(sites_nullable_int AnnotationSites Swig -DFIXTURE_SITES_NULLABLE_INT
    "nullable site 'count' of 'fixture::nullableInteger' is not a pointer")
_entropy_expect_located_error(sites_nullable_return AnnotationSites Swig -DFIXTURE_SITES_NULLABLE_RETURN
    "nullable site 'return' of 'fixture::nullableIntegerResult' is not a pointer")

_entropy_generate_variant(sites_string AnnotationSites Swig -DFIXTURE_SITES_STRING)

if(NOT "${_entropy_result}" STREQUAL "0" OR NOT _entropy_log MATCHES "AnnotationSites\\.h:[0-9]+: warning: unclaimed operand 1 \\('\"customCName\"'\\)")
    message(SEND_ERROR "CheckUnsupportedShapes: a string first operand must warn as unclaimed, got ${_entropy_result}\n${_entropy_log}")
endif()

# Rejected input must leave the complete previous output set intact, including its description.
# The shared command checker must reject the wrong status even when the expected text was printed.
file(WRITE "${WORK_DIR}/oracle-success.cmake" "message(\"expected diagnostic\")\n")
file(WRITE "${WORK_DIR}/oracle-failure.cmake" "message(FATAL_ERROR \"expected diagnostic\")\n")
foreach(_entropy_oracle IN ITEMS success failure)
    if(_entropy_oracle STREQUAL "success")
        set(_entropy_wrong_exit 1)
    else()
        set(_entropy_wrong_exit 0)
    endif()
    file(WRITE "${WORK_DIR}/oracle-command.cmake"
        "set(_entropy_command [==[${CMAKE_COMMAND};-P;${WORK_DIR}/oracle-${_entropy_oracle}.cmake]==])\n"
        "set(_entropy_expected_exit ${_entropy_wrong_exit})\n"
        "set(_entropy_expected_regex [==[expected diagnostic]==])\n")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DCOMMAND_FILE=${WORK_DIR}/oracle-command.cmake"
        -P "${CMAKE_CURRENT_LIST_FILE}" TIMEOUT 15 RESULT_VARIABLE _entropy_oracle_result
        OUTPUT_VARIABLE _entropy_oracle_output ERROR_VARIABLE _entropy_oracle_error)
    if(NOT "${_entropy_oracle_result}" STREQUAL "1"
       OR NOT "${_entropy_oracle_output}\n${_entropy_oracle_error}" MATCHES "Expected exit ${_entropy_wrong_exit}")
        message(FATAL_ERROR "CheckUnsupportedShapes: command checker accepted a matching message with the wrong status")
    endif()
endforeach()

file(WRITE "${WORK_DIR}/Valid.h" "#include \"${SOURCE_DIR}/src/TypeSystem/Annotations.h\"\nstruct ENTROPY_CLASS() Valid {};\n")
file(WRITE "${WORK_DIR}/headers.txt" "${WORK_DIR}/Valid.h\n")
file(WRITE "${WORK_DIR}/preserved-flags.rsp" "${_entropy_flags}\n-I${WORK_DIR}\n")
set(_entropy_response_file "${WORK_DIR}/preserved-flags.rsp")
_entropy_generate(preserved --generate Reflect)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckUnsupportedShapes: preservation control failed\n${_entropy_log}")
endif()
set(_entropy_preserved_dir "${WORK_DIR}/preserved/output")
file(GLOB _entropy_preserved_files RELATIVE "${_entropy_preserved_dir}" "${_entropy_preserved_dir}/*")
set(_entropy_preserved_hashes "")
set(_entropy_preserved_times "")
foreach(_entropy_file IN LISTS _entropy_preserved_files)
    file(SHA256 "${_entropy_preserved_dir}/${_entropy_file}" _entropy_hash)
    list(APPEND _entropy_preserved_hashes "${_entropy_hash}")
    file(TIMESTAMP "${_entropy_preserved_dir}/${_entropy_file}" _entropy_time "%s.%f" UTC)
    list(APPEND _entropy_preserved_times "${_entropy_time}")
endforeach()

function(_entropy_check_preserved)
    file(GLOB files RELATIVE "${_entropy_preserved_dir}" "${_entropy_preserved_dir}/*")
    if(NOT files STREQUAL _entropy_preserved_files)
        message(FATAL_ERROR "CheckUnsupportedShapes: rejection changed the previous output set")
    endif()
    set(hashes "")
    set(times "")
    foreach(file IN LISTS files)
        file(SHA256 "${_entropy_preserved_dir}/${file}" hash)
        list(APPEND hashes "${hash}")
        file(TIMESTAMP "${_entropy_preserved_dir}/${file}" time "%s.%f" UTC)
        list(APPEND times "${time}")
    endforeach()
    if(NOT hashes STREQUAL _entropy_preserved_hashes)
        message(FATAL_ERROR "CheckUnsupportedShapes: rejection changed previous output contents")
    endif()
    if(NOT times STREQUAL _entropy_preserved_times)
        message(FATAL_ERROR "CheckUnsupportedShapes: unchanged output timestamps were modified")
    endif()
endfunction()

function(_entropy_expect_preserved diagnostic)
    execute_process(COMMAND "${TOOL}" --response-file "${_entropy_response_file}"
        --header-list "${WORK_DIR}/headers.txt" --output-dir "${_entropy_preserved_dir}"
        --source-root "${_entropy_bind_dir}" --name fixture --prefix Fx ${_entropy_select} ${ARGN}
        TIMEOUT 60 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    string(FIND "${output}\n${error}" "${diagnostic}" position)
    if(NOT "${result}" STREQUAL "1" OR position LESS 0)
        message(FATAL_ERROR "CheckUnsupportedShapes: expected rejection '${diagnostic}' (${result})\n${output}\n${error}")
    endif()
    _entropy_check_preserved()
endfunction()

_entropy_expect_preserved("named by --describe matches no declaration" --describe Missing --generate Reflect)
file(WRITE "${WORK_DIR}/Invalid.h" "#error rejected input\n")
file(WRITE "${WORK_DIR}/headers.txt" "${WORK_DIR}/Invalid.h\n")
_entropy_expect_preserved("parse failed; nothing written" --generate Reflect)

# A successful regeneration of identical content must not recompile every generated consumer.
file(WRITE "${WORK_DIR}/headers.txt" "${WORK_DIR}/Valid.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${_entropy_response_file}"
    --header-list "${WORK_DIR}/headers.txt" --output-dir "${_entropy_preserved_dir}"
    --source-root "${_entropy_bind_dir}" --name fixture --prefix Fx ${_entropy_select} --generate Reflect
    TIMEOUT 60 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckUnsupportedShapes: identical regeneration failed\n${_entropy_output}\n${_entropy_error}")
endif()
_entropy_check_preserved()

# Staging rejects a non-file destination without publishing any earlier changed outputs or deleting that directory.
file(APPEND "${WORK_DIR}/Valid.h" "struct ENTROPY_CLASS() Added {};\n")
file(MAKE_DIRECTORY "${WORK_DIR}/publication-set" "${_entropy_preserved_dir}/fixture.zzblocked")
file(WRITE "${WORK_DIR}/publication-set/set.jsonc" "{\"format_version\":1,\"view\":\"Reflect\"}\n")
file(WRITE "${WORK_DIR}/publication-set/zzblocked.inja" "new output\n")
file(WRITE "${_entropy_preserved_dir}/fixture.zzblocked/sentinel" "keep this directory\n")
execute_process(COMMAND "${TOOL}" --response-file "${_entropy_response_file}"
    --header-list "${WORK_DIR}/headers.txt" --output-dir "${_entropy_preserved_dir}"
    --source-root "${_entropy_bind_dir}" --name fixture --prefix Fx ${_entropy_select}
    --generate Reflect --template-set "${WORK_DIR}/publication-set"
    TIMEOUT 60 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "1" OR NOT "${_entropy_output}\n${_entropy_error}" MATCHES "cannot replace directory.*containing an unrelated entry")
    message(FATAL_ERROR "CheckUnsupportedShapes: the blocked destination was not rejected\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${_entropy_preserved_dir}/fixture.zzblocked/sentinel" _entropy_sentinel)
if(NOT _entropy_sentinel STREQUAL "keep this directory\n")
    message(FATAL_ERROR "CheckUnsupportedShapes: the blocked destination was modified")
endif()
file(REMOVE_RECURSE "${_entropy_preserved_dir}/fixture.zzblocked")
_entropy_check_preserved()

if(WIN32)
    # Windows sharing permits reading the old contents while denying the late rename. Earlier replacements
    # and a newly created output must be rolled back, including their timestamps, after that real I/O failure.
    find_program(_entropy_powershell NAMES powershell REQUIRED)
    file(REMOVE "${WORK_DIR}/publication-set/zzblocked.inja")
    file(WRITE "${WORK_DIR}/publication-set/created.inja" "created before the locked output\n")
    file(WRITE "${WORK_DIR}/LockedPublication.ps1" [=[
param([string]$Tool, [string]$Response, [string]$Headers, [string]$Output, [string]$SourceRoot, [string]$TemplateSet)
$locked = [IO.File]::Open((Join-Path $Output 'fixture.description.json'), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
try {
    & $Tool --response-file $Response --header-list $Headers --output-dir $Output --source-root $SourceRoot --name fixture --prefix Fx --select entropy::class --select entropy::function --select entropy::field --generate Reflect --template-set $TemplateSet
    $result = $LASTEXITCODE
} finally {
    $locked.Dispose()
}
exit $result
]=])
    execute_process(COMMAND "${_entropy_powershell}" -NoProfile -ExecutionPolicy Bypass -File "${WORK_DIR}/LockedPublication.ps1"
        -Tool "${TOOL}" -Response "${_entropy_response_file}" -Headers "${WORK_DIR}/headers.txt"
        -Output "${_entropy_preserved_dir}" -SourceRoot "${_entropy_bind_dir}" -TemplateSet "${WORK_DIR}/publication-set"
        TIMEOUT 60 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "1" OR NOT "${_entropy_output}\n${_entropy_error}" MATCHES "cannot publish '[^']*fixture.description.json'")
        message(FATAL_ERROR "CheckUnsupportedShapes: the late publication failure was not exercised\n${_entropy_output}\n${_entropy_error}")
    endif()
    _entropy_check_preserved()
endif()

# Recovery after the failed attempt publishes the changed set and leaves no staging directory behind.
execute_process(COMMAND "${TOOL}" --response-file "${_entropy_response_file}"
    --header-list "${WORK_DIR}/headers.txt" --output-dir "${_entropy_preserved_dir}"
    --source-root "${_entropy_bind_dir}" --name fixture --prefix Fx ${_entropy_select} --generate Reflect
    TIMEOUT 60 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckUnsupportedShapes: recovery generation failed\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${_entropy_preserved_dir}/fixture.reflect.h" _entropy_recovered)
file(GLOB _entropy_staging "${_entropy_preserved_dir}/.fixture.pending*")
if(NOT _entropy_recovered MATCHES "FxAddedReflectedType" OR _entropy_staging)
    message(FATAL_ERROR "CheckUnsupportedShapes: recovery did not publish all outputs or clean staging files")
endif()
