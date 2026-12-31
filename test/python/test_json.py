import gc
import subprocess
import sys

import constants
import pytest

import osrm

data_path = constants.data_path
three_test_coordinates = constants.three_test_coordinates
two_test_coordinates = constants.two_test_coordinates


class TestJSONContainer:
    osrm_py = osrm.OSRM(storage_config=data_path, use_shared_memory=False)

    def _route_response(self, **kwargs):
        params = osrm.RouteParameters(coordinates=two_test_coordinates, **kwargs)
        return self.osrm_py.Route(params)

    def _table_response(self):
        params = osrm.TableParameters(
            coordinates=three_test_coordinates,
            annotations=["duration"],
        )
        return self.osrm_py.Table(params)

    def test_empty_containers(self):
        empty_arr = osrm.Array()
        assert len(empty_arr) == 0
        assert not empty_arr
        assert repr(empty_arr) == "[]"
        assert list(empty_arr) == []

        empty_obj = osrm.Object()
        assert len(empty_obj) == 0
        assert not empty_obj
        assert repr(empty_obj) == "{}"
        assert list(empty_obj) == []
        assert "missing" not in empty_obj

        with pytest.raises(IndexError):
            _ = empty_arr[0]
        with pytest.raises(IndexError):
            _ = empty_arr[-1]
        with pytest.raises(IndexError):
            _ = empty_obj["missing"]

    def test_object_and_array_basics(self):
        res = self._route_response(geometries="geojson")
        assert isinstance(res, osrm.Object)
        assert bool(res)
        assert len(res) > 0
        assert "code" in res
        assert "routes" in res
        assert "does_not_exist" not in res
        assert "code" in list(res)
        assert "'code': 'Ok'" in repr(res)

        routes = res["routes"]
        assert isinstance(routes, osrm.Array)
        assert bool(routes)
        assert len(routes) >= 1
        assert repr(routes).startswith("[{")

        with pytest.raises(IndexError):
            _ = res["does_not_exist"]

    def test_all_json_value_types(self):
        route_res = self._route_response(steps=True, geometries="geojson")
        assert isinstance(route_res["code"], str)
        assert route_res["code"] == "Ok"
        assert isinstance(route_res["routes"][0]["distance"], float)
        assert isinstance(route_res["routes"][0], osrm.Object)
        assert isinstance(route_res["routes"][0]["geometry"]["coordinates"], osrm.Array)

        entries = [
            entry
            for step in route_res["routes"][0]["legs"][0]["steps"]
            for intersection in step["intersections"]
            for entry in intersection["entry"]
        ]
        assert any(entry is True for entry in entries)
        assert any(entry is False for entry in entries)

        match_params = osrm.MatchParameters(
            coordinates=[
                *three_test_coordinates,
                (7.45, 43.75),
            ],
            timestamps=[1, 20, 40, 60],
            radiuses=[50.0, 50.0, 50.0, 5.0],
        )
        match_res = self.osrm_py.Match(match_params)
        tracepoints = list(match_res["tracepoints"])
        assert any(tp is None for tp in tracepoints)
        assert any(isinstance(tp, osrm.Object) for tp in tracepoints)

    def test_array_lazy_iteration(self):
        res = self._table_response()
        rows = res["durations"]
        row = rows[0]
        assert rows is res["durations"]
        assert next(iter(rows)) is row

        it = iter(row)
        assert iter(it) is it

        collected = []
        for _ in range(len(row)):
            collected.append(next(it))
        with pytest.raises(StopIteration):
            next(it)
        assert collected == list(row)

        # Early break without exhausting the iterator
        first_only = None
        for val in row:
            first_only = val
            break
        assert first_only == row[0]

        # Repeated independent iterations
        assert list(row) == list(row)

        # Concurrent independent iterators over the same Array
        it_a = iter(row)
        it_b = iter(row)
        assert next(it_a) == row[0]
        assert next(it_a) == row[1]
        assert next(it_b) == row[0]
        assert next(it_a) == row[2]
        assert next(it_b) == row[1]

    def test_array_indexing_and_edge_cases(self):
        res = self._table_response()
        row = res["durations"][0]
        n = len(row)
        assert n == 3

        assert row[0] == row[-n]
        assert row[n - 1] == row[-1]
        assert [row[i] for i in range(-n, 0)] == list(row)

        for index in (n, -n - 1, -(2**62), sys.maxsize, -sys.maxsize - 1, 2**100, -(2**100)):
            with pytest.raises(IndexError):
                _ = row[index]

        with pytest.raises(TypeError):
            _ = row[1.0]
        with pytest.raises(TypeError):
            _ = row[0:1]

    def test_nested_lifetime_and_gc_safety(self):
        res = self._table_response()
        row = res["durations"][0]
        del res
        gc.collect()
        assert len(row) == 3
        copied = list(row)
        expected = [row[i] for i in range(len(row))]
        del row
        gc.collect()
        assert copied == expected

        # Explicit 2-tier iterator -> element lifetime chain
        res = self._table_response()
        it = iter(res["durations"])
        del res
        gc.collect()
        row = next(it)
        del it
        gc.collect()
        assert len(row) == 3
        assert len(list(row)) == 3

        # Nested Object view survives dropping parent response
        res = self._route_response(geometries="geojson")
        leg = res["routes"][0]["legs"][0]
        del res
        gc.collect()
        assert leg["distance"] >= 0

    def test_subprocess_no_nanobind_leaks(self):
        script = f"""
import gc
import osrm

eng = osrm.OSRM(storage_config={data_path!r}, use_shared_memory=False)
table_params = osrm.TableParameters(
    coordinates={three_test_coordinates!r},
    annotations=["duration"],
)
res = eng.Table(table_params)
it = iter(res["durations"])
del res
gc.collect()
row = next(it)
del it
gc.collect()
assert len(row) == 3
_ = list(row)
del row

res = eng.Table(table_params)
for r in res["durations"]:
    for _val in r:
        break
    break
del res, r

route_params = osrm.RouteParameters(
    coordinates={two_test_coordinates!r},
    geometries="geojson",
)
route = eng.Route(route_params)
leg = route["routes"][0]["legs"][0]
coords = route["routes"][0]["geometry"]["coordinates"]
first_coord = next(iter(coords))
del route, coords
gc.collect()
assert leg["distance"] >= 0
assert len(first_coord) == 2
del leg, first_coord, eng
gc.collect()
"""
        proc = subprocess.run(
            [sys.executable, "-c", script],
            capture_output=True,
            text=True,
            encoding="utf-8",
            check=False,
        )
        assert proc.returncode == 0, f"stderr: {proc.stderr}"
        assert "nanobind: leaked" not in proc.stderr
