@routing @testbot @matrix
Feature: Table searches with equal rounded weights at an intersection

    Background:
        Given the profile "testbot"
        And the node locations
            | node | lon       | lat    |
            | a    | 28.909    | 41     |
            | b    | 28.91     | 41     |
            | c    | 28.911    | 41     |
            | d    | 28.91     | 41.001 |
            | e    | 28.911    | 41.001 |
            | 1    | 28.910001 | 41     |
            | 2    | 28.91     | 41     |
            | 3    | 28.911    | 41     |

    # b offers several snapping candidates. Travelling from 1 back to b must
    # use the loop; a candidate on the outgoing road cannot be used backwards.
    Scenario: A junction keeps its legal alternatives when a zero-cost pairing is backwards
        Given the ways
            | nodes | oneway |
            | ab    | no     |
            | bc    | yes    |
            | ce    | yes    |
            | ed    | yes    |
            | db    | yes    |

        When I request a travel distance matrix I should get
            |   | b        | 1   |
            | b | 0        | 0.1 |
            | 1 | 390 +- 2 | 0   |
        When I request a travel distance matrix I should get
            |   | b        | 1 |
            | 1 | 390 +- 2 | 0 |
        When I request a travel distance matrix I should get
            |   | b        |
            | b | 0        |
            | 1 | 390 +- 2 |
        When I request a travel distance matrix I should get
            |   | b        | 1   |
            | b | 0        | 0.1 |
            | 1 | 390 +- 2 | 0   |
            | 2 | 0        | 0.1 |
        When I request a travel distance matrix I should get
            |   | 1   |
            | b | 0.1 |
        When I request a travel distance matrix I should get
            |   | b     |
            | 1 | 390.3 |
        When I request a travel time matrix I should get
            |   | b  |
            | 1 | 39 |
        When I request a travel distance matrix I should get
            |   | 2 |
            | b | 0 |
        When I request a travel time matrix I should get
            |   | 2 |
            | b | 0 |

    Scenario: Unrelated junction candidates do not make reverse one-way travel reachable
        Given the ways
            | nodes | oneway |
            | ab    | no     |
            | bc    | yes    |
            | ce    | yes    |

        When I request a travel distance matrix I should get
            |   | b | 1   |
            | b | 0 | 0.1 |
            | 1 |   | 0   |
        When I request a travel distance matrix I should get
            |   | b | 1 |
            | 1 |   | 0 |
        When I request a travel distance matrix I should get
            |   | b |
            | b | 0 |
            | 1 |   |
        When I request a travel distance matrix I should get
            |   | b | 1   |
            | b | 0 | 0.1 |
            | 1 |   | 0   |
            | 2 | 0 | 0.1 |
        When I request a travel distance matrix I should get
            |   | b |
            | 1 |   |
        When I request a travel time matrix I should get
            |   | b |
            | 1 |   |
        When I request a travel distance matrix I should get
            |   | 1   |
            | b | 0.1 |
        When I request a travel distance matrix I should get
            |   | 2 |
            | b | 0 |

    # Bearings select the segments on either side of c, which is an interior
    # geometry vertex of this way. They are two representations of one position.
    Scenario: Adjacent snapped segments at the same vertex need no detour
        Given the ways
            | nodes | oneway |
            | abced | yes    |
        And the query options
            | bearings | 0,10;90,10 |

        When I request a travel distance matrix I should get
            |   | c | 3 |
            | c | 0 | 0 |
            | 3 | 0 | 0 |
        When I request a travel time matrix I should get
            |   | c | 3 |
            | c | 0 | 0 |
            | 3 | 0 | 0 |

        # Non-square requests list destination coordinates before source coordinates.
        Given the query options
            | bearings | 0,10;90,10;0,10 |
        When I request a travel distance matrix I should get
            |   | c | 3 |
            | c | 0 | 0 |
        When I request a travel time matrix I should get
            |   | c | 3 |
            | c | 0 | 0 |

        Given the query options
            | bearings | 90,10;0,10;90,10 |
        When I request a travel distance matrix I should get
            |   | 3 |
            | c | 0 |
            | 3 | 0 |
        When I request a travel time matrix I should get
            |   | 3 |
            | c | 0 |
            | 3 | 0 |

    # 7 and 8 snap to xy about 4 cm apart. Both snapped coordinates round to the
    # same value. The speed file makes the weight and the duration of xy round
    # differently. Way zv only adds a turn: without a turn, osrm-contract and
    # osrm-customize fail when they apply the speed file.
    Scenario Outline: Points that snap to the same rounded coordinate keep their order
        Given the node locations
            | node | lon      | lat      | id   |
            | w    | -0.001   | -0.0004  | 1001 |
            | x    | 0        | 0        | 1002 |
            | y    | 0.0001   | 0.00004  | 1003 |
            | z    | 0.001    | 0.0004   | 1004 |
            | v    | 0.001    | 0.0014   |      |
            | 7    | 0.000014 | 0.000037 |      |
            | 8    | 0.000014 | 0.000038 |      |
            | 9    | 0.000014 | 0.000037 |      |
        And the ways
            | nodes | oneway |
            | wxyz  | yes    |
            | zv    | yes    |
        And the contract extra arguments "--segment-speed-file {speeds_file}"
        And the customize extra arguments "--segment-speed-file {speeds_file}"
        And the speed file
        """
        1002,1003,1,12
        """
        And the query options
            | scale_factor | <scale> |

        When I request a travel time matrix I should get
            |   | 7 | 8          |
            | 7 | 0 | <duration> |
            | 8 |   | 0          |
        When I request a travel time matrix I should get
            |   | 7 | 8          |
            | 7 | 0 | <duration> |
        When I request a travel time matrix I should get
            |   | 7 |
            | 7 | 0 |
            | 8 |   |
        When I request a travel time matrix I should get
            |   | 7 | 8          |
            | 7 | 0 | <duration> |
            | 8 |   | 0          |
            | 9 | 0 | <duration> |
        When I request a travel distance matrix I should get
            |   | 7 | 8 |
            | 7 | 0 | 0 |
            | 8 |   | 0 |
        When I request a travel time matrix I should get
            |   | 8          |
            | 7 | <duration> |
        When I request a travel time matrix I should get
            |   | 7 |
            | 8 |   |
        When I request a travel time matrix I should get
            |   | 9 |
            | 7 | 0 |
        When I request a travel distance matrix I should get
            |   | 8 |
            | 7 | 0 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 8 |   |

        Examples:
            | scale | duration |
            | 1     | 0.1      |
            | 1.6   | 0.2      |

    # The same points on a two-way road. From 8 to 7, the reverse direction gives
    # a legal path. The forward direction gives a backwards path with less weight.
    # The table must use the legal path.
    Scenario Outline: A backwards path on a two-way road does not replace the legal path
        Given the node locations
            | node | lon      | lat      | id   |
            | w    | -0.001   | -0.0004  | 1001 |
            | x    | 0        | 0        | 1002 |
            | y    | 0.0001   | 0.00004  | 1003 |
            | z    | 0.001    | 0.0004   | 1004 |
            | 7    | 0.000014 | 0.000037 |      |
            | 8    | 0.000014 | 0.000038 |      |
            | 9    | 0.000014 | 0.000037 |      |
        And the ways
            | nodes |
            | wxyz  |
        And the contract extra arguments "--segment-speed-file {speeds_file}"
        And the customize extra arguments "--segment-speed-file {speeds_file}"
        And the speed file
        """
        1002,1003,1,12
        """
        And the query options
            | scale_factor | <scale> |

        When I request a travel time matrix I should get
            |   | 7          | 8          |
            | 7 | 0          | <duration> |
            | 8 | <duration> | 0          |
        When I request a travel time matrix I should get
            |   | 7          | 8 |
            | 8 | <duration> | 0 |
        When I request a travel time matrix I should get
            |   | 7          |
            | 7 | 0          |
            | 8 | <duration> |
        When I request a travel time matrix I should get
            |   | 7          | 8          |
            | 7 | 0          | <duration> |
            | 8 | <duration> | 0          |
            | 9 | 0          | <duration> |
        When I request a travel time matrix I should get
            |   | 8          |
            | 7 | <duration> |
        When I request a travel time matrix I should get
            |   | 7          |
            | 8 | <duration> |
        When I request a travel time matrix I should get
            |   | 9 |
            | 7 | 0 |
        When I request a travel distance matrix I should get
            |   | 8 |
            | 7 | 0 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 8 | 0 |

        Examples:
            | scale | duration |
            | 1     | 0.1      |
            | 1.6   | 0.2      |

    # The way uses oneway=-1, so traffic moves against the drawing direction.
    # Thus 7 is in front of 8, and there is no route from 7 to 8. Way wv only
    # adds a turn.
    Scenario Outline: Points that snap to the same rounded coordinate keep their order on a reversed one-way road
        Given the node locations
            | node | lon      | lat      | id   |
            | w    | -0.001   | -0.0004  | 1001 |
            | x    | 0        | 0        | 1002 |
            | y    | 0.0001   | 0.00004  | 1003 |
            | z    | 0.001    | 0.0004   | 1004 |
            | v    | -0.001   | -0.0014  |      |
            | 7    | 0.000014 | 0.000037 |      |
            | 8    | 0.000014 | 0.000038 |      |
            | 9    | 0.000014 | 0.000037 |      |
        And the ways
            | nodes | oneway |
            | wxyz  | -1     |
            | wv    | yes    |
        And the contract extra arguments "--segment-speed-file {speeds_file}"
        And the customize extra arguments "--segment-speed-file {speeds_file}"
        And the speed file
        """
        1003,1002,1,12
        """
        And the query options
            | scale_factor | <scale> |

        When I request a travel time matrix I should get
            |   | 7          | 8 |
            | 7 | 0          |   |
            | 8 | <duration> | 0 |
        When I request a travel time matrix I should get
            |   | 7 | 8 |
            | 7 | 0 |   |
        When I request a travel time matrix I should get
            |   | 7          |
            | 7 | 0          |
            | 8 | <duration> |
        When I request a travel time matrix I should get
            |   | 7          | 8 |
            | 7 | 0          |   |
            | 8 | <duration> | 0 |
            | 9 | 0          |   |
        When I request a travel time matrix I should get
            |   | 7          |
            | 8 | <duration> |
        When I request a travel time matrix I should get
            |   | 8 |
            | 7 |   |
        When I request a travel time matrix I should get
            |   | 9 |
            | 7 | 0 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 8 | 0 |
        When I request a travel distance matrix I should get
            |   | 8 |
            | 7 |   |

        Examples:
            | scale | duration |
            | 1     | 0.1      |
            | 1.6   | 0.2      |

    # At this speed, each segment has a weight of 1. Thus 7 and 8 have equal
    # rounded weights, but they are 30 m apart.
    Scenario: Points far apart with equal rounded weights keep their order
        Given the node locations
            | node | lon     | lat |
            | l    | 0       | 0   |
            | m    | 0.0009  | 0   |
            | 7    | 0.00027 | 0   |
            | 8    | 0.00054 | 0   |
            | 9    | 0.00027 | 0   |
        And the ways
            | nodes | oneway | maxspeed:forward |
            | lm    | yes    | 10000            |

        When I request a travel distance matrix I should get
            |   | 7 | 8       |
            | 7 | 0 | 30 +- 1 |
            | 8 |   | 0       |
        When I request a travel time matrix I should get
            |   | 7 | 8 |
            | 7 | 0 | 0 |
            | 8 |   | 0 |
        When I request a travel distance matrix I should get
            |   | 7 | 8       |
            | 7 | 0 | 30 +- 1 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 7 | 0 |
            | 8 |   |
        When I request a travel distance matrix I should get
            |   | 7 | 8       |
            | 7 | 0 | 30 +- 1 |
            | 8 |   | 0       |
            | 9 | 0 | 30 +- 1 |
        When I request a travel distance matrix I should get
            |   | 8    |
            | 7 | 30.1 |
        When I request a travel time matrix I should get
            |   | 8 |
            | 7 | 0 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 8 |   |
        When I request a travel distance matrix I should get
            |   | 9 |
            | 7 | 0 |

    # 7 and 8 are on opposite sides of the road. Both snap to the same position.
    # Thus the travel between them costs 0 in each direction.
    Scenario: Points on opposite sides of the road share one position
        Given the node locations
            | node | lon    | lat      |
            | p    | -0.001 | 0        |
            | q    | 0.001  | 0        |
            | 7    | 0.0002 | 0.00003  |
            | 8    | 0.0002 | -0.00003 |
        And the ways
            | nodes | oneway |
            | pq    | yes    |

        When I request a travel time matrix I should get
            |   | 7 | 8 |
            | 7 | 0 | 0 |
            | 8 | 0 | 0 |
        When I request a travel distance matrix I should get
            |   | 7 | 8 |
            | 7 | 0 | 0 |
            | 8 | 0 | 0 |
        When I request a travel distance matrix I should get
            |   | 7 | 8 |
            | 8 | 0 | 0 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 7 | 0 |
            | 8 | 0 |

    # 7 and 8 are 0.3 m apart on a 4 km one-way road. The mean latitude of p and
    # each point is near 47.40, where the distance calculation changes to a
    # different scale. The distance from 7 to 8 must not become negative.
    Scenario: Points on a long road keep a positive distance where the distance scale changes
        Given the node locations
            | node | lon      | lat       |
            | p    | 0        | 47.39     |
            | q    | 0.03     | 47.42     |
            | 7    | 0.019999 | 47.409999 |
            | 8    | 0.020001 | 47.410001 |
        And the ways
            | nodes | oneway |
            | pq    | yes    |

        When I request a travel distance matrix I should get
            |   | 7 | 8   |
            | 7 | 0 | 0.3 |
            | 8 |   | 0   |
        When I request a travel distance matrix I should get
            |   | 7 | 8   |
            | 7 | 0 | 0.3 |
        When I request a travel distance matrix I should get
            |   | 8   |
            | 7 | 0.3 |
            | 8 | 0   |
        When I request a travel distance matrix I should get
            |   | 8   |
            | 7 | 0.3 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 8 |   |

    # The road is 11 km long and goes north at latitude 80. There, the position of a
    # point in the Web Mercator projection is not in proportion to its distance on the
    # ground. The table must give the same distance as the route.
    Scenario: A point on a long road at a high latitude has the same distance in the table and the route
        Given the node locations
            | node | lon | lat   |
            | p    | 0   | 80    |
            | q    | 0   | 80.1  |
            | 7    | 0   | 80    |
            | 8    | 0   | 80.05 |
        And the ways
            | nodes | oneway |
            | pq    | yes    |

        When I route I should get
            | from | to | route | distance |
            | 7    | 8  | pq,pq | 5583m    |
        When I request a travel distance matrix I should get
            |   | 7 | 8    |
            | 7 | 0 | 5583 |
            | 8 |   | 0    |

    # The way has traffic in both directions. qr is 2,200 km long, and rs, st, tu
    # and uv are each 0.1 m long. 7 and 8 are 0.2 m apart, on the two sides of q.
    # From 8 to 7, the travel goes against the drawing direction of the way. The
    # distance must not be negative in either direction.
    Scenario: A long segment before short segments keeps a positive reverse distance
        Given the node locations
            | node | lon       | lat |
            | p    | -0.001    | 0   |
            | q    | 0         | 0   |
            | r    | 20        | 0   |
            | s    | 20.000001 | 0   |
            | t    | 20.000002 | 0   |
            | u    | 20.000003 | 0   |
            | v    | 20.000004 | 0   |
            | 7    | -0.000001 | 0   |
            | 8    | 0.000001  | 0   |
        And the ways
            | nodes   |
            | pqrstuv |

        When I request a travel distance matrix I should get
            |   | 7            | 8   |
            | 7 | 0            | 0.2 |
            | 8 | 0.25 +- 0.25 | 0   |
        When I request a travel distance matrix I should get
            |   | 7            | 8 |
            | 8 | 0.25 +- 0.25 | 0 |
        When I request a travel distance matrix I should get
            |   | 7            |
            | 7 | 0            |
            | 8 | 0.25 +- 0.25 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 8 | 0 |
        When I request a travel distance matrix I should get
            |   | 8   |
            | 7 | 0.2 |

    # b and f have identical coordinates but are distinct road positions. The
    # one-way road goes around the block between them without a junction there.
    Scenario: Returning to the same coordinate does not erase intervening travel
        Given the node locations
            | node | lon   | lat    |
            | f    | 28.91 | 41     |
            | g    | 28.91 | 40.999 |
            | 4    | 28.91 | 41     |
            | 5    | 28.91 | 41     |
            | 6    | 28.91 | 41     |
        And the ways
            | nodes   | highway | oneway |
            | abcedfg | primary | yes    |
        And the query options
            | bearings | 90,10;180,10 |

        When I request a travel distance matrix I should get
            |   | 4 | 5        |
            | 4 | 0 | 390 +- 2 |
            | 5 |   | 0        |
        When I request a travel time matrix I should get
            |   | 4 | 5       |
            | 4 | 0 | 39 +- 1 |
            | 5 |   | 0       |

        Given the query options
            | bearings | 90,10;180,10;180,10 |
        When I request a travel distance matrix I should get
            |   | 4 | 5 |
            | 5 |   | 0 |

        Given the query options
            | bearings | 90,10;90,10;180,10 |
        When I request a travel distance matrix I should get
            |   | 4 |
            | 4 | 0 |
            | 5 |   |

        Given the query options
            | bearings | 90,10;180,10;90,10;180,10;90,10 |
        When I request a travel distance matrix I should get
            |   | 4 | 5        |
            | 4 | 0 | 390 +- 2 |
            | 5 |   | 0        |
            | 6 | 0 | 390 +- 2 |

        # 1-to-1 requests list destination coordinate before source coordinate.
        Given the query options
            | bearings | 180,10;90,10 |
        When I request a travel distance matrix I should get
            |   | 5     |
            | 4 | 390.4 |
        When I request a travel time matrix I should get
            |   | 5  |
            | 4 | 39 |

        Given the query options
            | bearings | 90,10;180,10 |
        When I request a travel distance matrix I should get
            |   | 4 |
            | 5 |   |

        Given the query options
            | bearings | 90,10;90,10 |
        When I request a travel distance matrix I should get
            |   | 6 |
            | 4 | 0 |

    # The endpoints are at 180 and -180 longitude on the equator, so the wrapped
    # length is zero while the projection still yields ratio 1 at the end.
    Scenario: A one-way road between opposite antimeridian longitudes completes without aborting
        Given the node locations
            | node | lon  | lat |
            | p    | 180  | 0   |
            | q    | -180 | 0   |
        And the ways
            | nodes | oneway |
            | pq    | yes    |

        When I request a travel time matrix I should get
            |   | p   | q   |
            | p | 0   | 0.1 |
            | q |     | 0   |
        When I request a travel distance matrix I should get
            |   | p | q |
            | p | 0 | 0 |
            | q |   | 0 |
        When I request a travel distance matrix I should get
            |   | p | q |
            | q |   | 0 |
        When I request a travel distance matrix I should get
            |   | p |
            | p | 0 |
            | q |   |

    # The one-way road crosses the antimeridian at high latitude. Partial
    # distances along the segment must wrap longitude the same way as the full
    # segment length so the forward distance is nonnegative.
    Scenario: Points near the antimeridian keep a nonnegative forward distance
        Given the node locations
            | node | lon         | lat       |
            | p    | 179.999999  | 84.8      |
            | q    | -179.999999 | 85        |
            | 7    | -179.963999 | 84.999980 |
            | 8    | -179.985599 | 84.999992 |
        And the ways
            | nodes | oneway |
            | pq    | yes    |

        When I request a travel time matrix I should get
            |   | 7 | 8   |
            | 7 | 0 | 0.2 |
            | 8 |   | 0   |
        When I request a travel distance matrix I should get
            |   | 7 | 8   |
            | 7 | 0 | 1.3 |
            | 8 |   | 0   |
        When I request a travel distance matrix I should get
            |   | 7 | 8   |
            | 7 | 0 | 1.3 |
        When I request a travel distance matrix I should get
            |   | 7 | 8 |
            | 8 |   | 0 |
        When I request a travel distance matrix I should get
            |   | 8   |
            | 7 | 1.3 |
            | 8 | 0   |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 7 | 0 |
            | 8 |   |
        When I request a travel distance matrix I should get
            |   | 8   |
            | 7 | 1.3 |
        When I request a travel time matrix I should get
            |   | 8   |
            | 7 | 0.2 |
        When I request a travel distance matrix I should get
            |   | 7 |
            | 8 |   |

    # Isolated 2-node edge-based cycle 0 -> 1 -> 0: a single two-way road prq
    # compresses r into two opposite edge-based nodes connected by dead-end
    # U-turns at q and p. Bearings select only the eastbound node 0 at every
    # snap, so 7 -> 8 goes directly while 8 -> 7 must traverse the full 2-node
    # loop (including two 20 s testbot U-turn penalties).
    Scenario: Two-node isolated loop component handles 1-to-1 same-edge direct and forced detour
        Given the extract extra arguments "--small-component-size 1"
        And the partition extra arguments "--small-component-size 1 --max-cell-sizes 2,4,8,16"
        And the node locations
            | node | lon     | lat     |
            | p    | 0       | 0       |
            | r    | 0.001   | 0.0005  |
            | q    | 0.002   | 0       |
            | 7    | 0.0009  | 0.00045 |
            | 8    | 0.0011  | 0.00045 |
            | 9    | 0.0009  | 0.00045 |
        And the ways
            | nodes | oneway |
            | prq   | no     |
        And the query options
            | bearings | 90,35;90,35 |

        When I request a travel distance matrix I should get
            |   | 7     | 8    |
            | 7 | 0     | 24.9 |
            | 8 | 472.3 | 0    |
        When I request a travel time matrix I should get
            |   | 7    | 8   |
            | 7 | 0    | 2.5 |
            | 8 | 87.1 | 0   |
        When I request a travel distance matrix I should get
            |   | 8    |
            | 7 | 24.9 |
        When I request a travel distance matrix I should get
            |   | 7     |
            | 8 | 472.3 |
        When I request a travel time matrix I should get
            |   | 8   |
            | 7 | 2.5 |
        When I request a travel time matrix I should get
            |   | 7    |
            | 8 | 87.1 |
        When I request a travel distance matrix I should get
            |   | 9 |
            | 7 | 0 |
        When I request a travel time matrix I should get
            |   | 9 |
            | 7 | 0 |
