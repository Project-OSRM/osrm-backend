@isochrone @testbot
Feature: MLD isochrone service

    Background:
        Given the profile "testbot"
        And the node locations
            | node | lon   | lat |
            | a    | 0.000 | 0   |
            | b    | 0.003 | 0   |
            | c    | 0.006 | 0   |
        And the ways
            | nodes | oneway |
            | abc   | yes    |

    @with_mld
    Scenario: Outbound and inbound contours run on a standard dataset
        When I request /isochrone/v1/driving/0.003,0?contours_seconds=30,90
        Then the isochrone response should contain 2 MultiPolygon features
        When I request /isochrone/v1/driving/0.003,0?contours_seconds=30,90&direction=inbound&polygons=false
        Then the isochrone response should contain 2 MultiLineString features

    @with_mld
    Scenario: Bad input does not return partial contours
        When I request /isochrone/v1/driving/0.003,0?contours_seconds=30,3601
        Then the isochrone should fail with TooBig
        When I request /isochrone/v1/driving/0.003,0?contours_seconds=30&cell_size=0
        Then the isochrone should fail with InvalidOptions
        When I request /isochrone/v1/driving/0.003,0?contours_seconds=30&direction=reverse
        Then the isochrone should fail with InvalidQuery

    @with_ch
    Scenario: CH does not support isochrones yet
        When I request /isochrone/v1/driving/0.003,0?contours_seconds=30
        Then the isochrone should fail with NotImplemented
