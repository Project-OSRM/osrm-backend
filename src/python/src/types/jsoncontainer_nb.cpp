#include "python/types/jsoncontainer_nb.hpp"
#include "util/json_container.hpp"

#include <nanobind/make_iterator.h>
#include <nanobind/nanobind.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/string_view.h>

#include <cstddef>
#include <string_view>

namespace nb = nanobind;
namespace json = osrm::util::json;

void init_JSONContainer(nb::module_ &m)
{
    nb::class_<json::Object>(m, "Object")
        .def(nb::init<>())
        .def("__len__", [](const json::Object &obj) { return obj.values.size(); })
        .def("__bool__", [](const json::Object &obj) { return !obj.values.empty(); })
        .def("__repr__",
             [](const json::Object &obj)
             {
                 ValueStringifyVisitor visitor;
                 return visitor.visitobject(obj);
             })
        .def(
            "__getitem__",
            [](const json::Object &obj, std::string_view key) -> const json::Value &
            { return obj.values.at(key); },
            nb::rv_policy::reference_internal)
        .def("__contains__",
             [](const json::Object &obj, std::string_view key) { return obj.values.contains(key); })
        .def(
            "__iter__",
            [m](const json::Object &obj)
            {
                return nb::make_key_iterator(
                    m, "key_iterator", obj.values.begin(), obj.values.end());
            },
            nb::keep_alive<0, 1>());

    nb::class_<json::Array>(m, "Array")
        .def(nb::init<>())
        .def("__len__", [](const json::Array &arr) { return arr.values.size(); })
        .def("__bool__", [](const json::Array &arr) { return !arr.values.empty(); })
        .def("__repr__",
             [](const json::Array &arr)
             {
                 ValueStringifyVisitor visitor;
                 return visitor.visitarray(arr);
             })
        .def(
            "__getitem__",
            [](const json::Array &arr,
               nb::typed<nb::handle, Py_ssize_t> index) -> const json::Value &
            {
                auto i = PyNumber_AsSsize_t(index.ptr(), PyExc_IndexError);
                if (i == -1 && PyErr_Occurred())
                {
                    throw nb::python_error();
                }
                const auto size = static_cast<Py_ssize_t>(arr.values.size());
                if (i < 0)
                {
                    i += size;
                }
                if (i < 0 || i >= size)
                {
                    throw nb::index_error("Array index out of range");
                }
                return arr.values[static_cast<std::size_t>(i)];
            },
            nb::rv_policy::reference_internal)
        .def(
            "__iter__",
            [m](const json::Array &arr)
            {
                return nb::make_iterator<nb::rv_policy::reference_internal>(
                    m, "array_iterator", arr.values);
            },
            nb::keep_alive<0, 1>());

    nb::class_<json::String>(m, "String").def(nb::init<std::string>());
    nb::class_<json::Number>(m, "Number").def(nb::init<double>());

    // Not exposed: json::True, json::False, json::Null — they shadow Python builtins
}
