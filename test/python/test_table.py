import pytest
import sys
from threading import Event, Thread
import osrm
import constants

data_path = constants.data_path
mld_data_path = constants.mld_data_path
three_test_coordinates = constants.three_test_coordinates
two_test_coordinates = constants.two_test_coordinates


class TestTable:
    osrm_py = osrm.OSRM(storage_config=data_path, use_shared_memory=False)

    def test_table_annotations(self):
        table_params = osrm.TableParameters(
            coordinates=[three_test_coordinates[0], three_test_coordinates[1]],
            annotations=["distance"],
        )
        res = self.osrm_py.Table(table_params)
        assert res["distances"]
        assert "durations" not in res

        table_params = osrm.TableParameters(
            coordinates=[three_test_coordinates[0], three_test_coordinates[1]],
            annotations=["duration"],
        )
        res = self.osrm_py.Table(table_params)
        assert res["durations"]
        assert "distances" not in res

        table_params = osrm.TableParameters(
            coordinates=[three_test_coordinates[0], three_test_coordinates[1]],
            annotations=["duration", "distance"],
        )
        res = self.osrm_py.Table(table_params)
        assert res["durations"]
        assert res["distances"]

        table_params = osrm.TableParameters(
            coordinates=[three_test_coordinates[0], three_test_coordinates[1]]
        )
        res = self.osrm_py.Table(table_params)
        assert res["durations"]
        assert "distances" not in res

    def test_table_snapping(self):
        table_params = osrm.TableParameters(
            coordinates=[three_test_coordinates[0], three_test_coordinates[1]],
            snapping="any",
        )
        res = self.osrm_py.Table(table_params)
        assert res["durations"]

    # def test_table_annotation(self):
    #     tables = ["distance", "duration"]

    #     for annotation in tables:
    #         table_params = osrm.TableParameters(
    #             coordinates = [three_test_coordinates[0], three_test_coordinates[1]],
    #             annotations = [annotation]
    #         )
    #         res = self.osrm_py.Table(table_params)
    #
    #         rows = res[annotation]
    #         for i, col in enumerate(res[annotation]):
    #             assert(len(rows) == len(col))
    #             for j, row in enumerate(col):
    #                 if(i == j):
    #                     # check that diagonal is zero
    #                     assert(col[j] == 0)
    #                 else:
    #                     # everything else is non-zero and finite
    #                     assert(not col[j] == 0)
    #                     assert(math.isfinite(col[j]))
    #         assert(len(table_params.coordinates) == len(rows))

    #     for annotation in tables:
    #         table_params = osrm.TableParameters(
    #             coordinates = [three_test_coordinates[0], three_test_coordinates[1]],
    #             sources = [0],
    #             destinations = [0,1],
    #             annotations = [annotation]
    #         )
    #         res = self.osrm_py.Table(table_params)
    #
    #         rows = res[annotation]
    #         for i, col in enumerate(res[annotation]):
    #             assert(len(rows) == len(col))
    #             for j, row in enumerate(col):
    #                 if(i == j):
    #                     # check that diagonal is zero
    #                     assert(col[j] == 0)
    #                 else:
    #                     # everything else is non-zero and finite
    #                     assert(not col[j] == 0)
    #                     assert(math.isfinite(col[j]))
    #         assert(len(table_params.sources) == len(rows))

    def test_table_withoutwaypoints(self):
        table_params = osrm.TableParameters(coordinates=two_test_coordinates, annotations=["duration"])
        table_params.skip_waypoints = True
        res = self.osrm_py.Table(table_params)
        assert "sources" not in res
        assert "destinations" not in res

    def test_table_fallbackspeeds(self):
        table_params = osrm.TableParameters(
            coordinates=two_test_coordinates,
            annotations=["duration"],
            fallback_speed=1,
            fallback_coordinate_type="input",
        )
        res = self.osrm_py.Table(table_params)
        assert len(res["destinations"]) == 2
        assert len(res["fallback_speed_cells"]) == 0

    def test_table_invalidfallbackspeeds(self):
        osrm_py = osrm.OSRM(storage_config=mld_data_path, algorithm="MLD", use_shared_memory=False)
        table_params = osrm.TableParameters(
            coordinates=two_test_coordinates,
            annotations=["duration"],
            fallback_speed=-1,
        )
        with pytest.raises(RuntimeError) as ex:
            osrm_py.Table(table_params)
        assert str(ex.value) == "Invalid Table Parameters"

        table_params.fallback_speed = 10
        osrm_py.Table(table_params)

    def test_table_invalidscalefactor(self):
        osrm_py = osrm.OSRM(storage_config=mld_data_path, algorithm="MLD", use_shared_memory=False)
        table_params = osrm.TableParameters(
            coordinates=two_test_coordinates, annotations=["duration"], scale_factor=-1
        )
        with pytest.raises(RuntimeError) as ex:
            osrm_py.Table(table_params)
        assert str(ex.value) == "Invalid Table Parameters"

        table_params.scale_factor = 1
        osrm_py.Table(table_params)

    def test_table_concurrent_parameter_mutation(self):
        osrm_py = osrm.OSRM(storage_config=mld_data_path, algorithm="MLD", use_shared_memory=False)
        table_params = osrm.TableParameters(
            # 1000 coordinates around Monaco
            coordinates=[(7.41 + x * 0.0004, 43.725 + y * 0.0005) for x in range(40) for y in range(25)],
            annotations=["duration"],
        )

        mutation_thread_ready = Event()
        allow_mutation = Event()

        def mutate_parameters():
            mutation_thread_ready.set()
            allow_mutation.wait()
            table_params.skip_waypoints = True

        # Start the mutation thread and wait until it is ready.
        mutation_thread = Thread(target=mutate_parameters)
        mutation_thread.start()
        mutation_thread_ready.wait()

        switch_interval = sys.getswitchinterval()
        try:
            # Suppress periodic GIL switching during the test.
            sys.setswitchinterval(60)

            # Allow the mutation thread to proceed when the GIL is released.
            allow_mutation.set()
            res = osrm_py.Table(table_params)

            # Check whether the mutation occurred before joining the thread.
            parameters_mutated = table_params.skip_waypoints
        finally:
            # Restore normal scheduling and ensure the thread terminates.
            sys.setswitchinterval(switch_interval)
            allow_mutation.set()
            mutation_thread.join()

        # The parameters must have changed without affecting the response.
        assert parameters_mutated
        assert "sources" in res
        assert "destinations" in res
