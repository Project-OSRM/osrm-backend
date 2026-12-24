@routing @testbot @via
Feature: Force routing steps
    Background:
        Given the profile "testbot"

    Scenario: Direct routes with waypoints on same edge
        Given the node map
            """
              1   2
            a-------b
            |       |
            d-------c
            |       |
            e-------f
              3   4
            """

        And the ways
            | nodes | oneway |
            | ab    | no     |
            | ad    | no     |
            | bc    | no     |
            | cf    | no     |
            | dc    | no     |
            | de    | no     |
            | ef    | yes    |

        When I route I should get
            | waypoints | approaches        | weight | route          |
            | 1,2       |                   | 20     | ab,ab          |
            | 1,2       | curb curb         | 100    | ab,ad,dc,bc,ab |
            | 2,1       |                   | 20     | ab,ab          |
            | 2,1       | opposite opposite | 100    | ab,bc,dc,ad,ab |
            | 3,4       |                   | 20     | ef,ef          |
            | 4,3       |                   | 100    | ef,cf,dc,de,ef |

    Scenario: Via routes with waypoints on same edge
        Given the node map
            """
              1   2
            a-------b
            |       |
            d-5-----c
            |       |
            e-------f
              3   4
            """

        And the ways
            | nodes | oneway |
            | ab    | no     |
            | ad    | no     |
            | bc    | no     |
            | cf    | no     |
            | dc    | no     |
            | de    | no     |
            | ef    | yes    |

        When I route I should get
            | waypoints | approaches                     | weight | route                      |
            | 5,1,2     |                                | 59.8   | dc,ad,ab,ab,ab             |
            | 5,1,2     | unrestricted curb curb         | 180.2  | dc,bc,ab,ab,ab,ad,dc,bc,ab |
            | 5,2,1     |                                | 80.2   | dc,bc,ab,ab,ab             |
            | 5,2,1     | unrestricted opposite opposite | 159.8  | dc,ad,ab,ab,ab,bc,dc,ad,ab |
            | 5,3,4     |                                | 59.8   | dc,de,ef,ef,ef             |
            | 5,4,3     |                                | 159.8  | dc,de,ef,ef,ef,cf,dc,de,ef |


    Scenario: [U-turns allowed] Via routes with waypoints on same edge
        Given the node map
            """
              1   2
            a-------b
            |       |
            d-5-----c
            |       |
            e-------f
              3   4
            """

        And the ways
            | nodes | oneway |
            | ab    | no     |
            | ad    | no     |
            | bc    | no     |
            | cf    | no     |
            | dc    | no     |
            | de    | no     |
            | ef    | yes    |

        And the query options
            | continue_straight | false |

        When I route I should get
            | waypoints | approaches                     | weight | route                      |
            | 5,1,2     |                                | 59.8   | dc,ad,ab,ab,ab             |
            | 5,1,2     | unrestricted curb curb         | 180.2  | dc,bc,ab,ab,ab,ad,dc,bc,ab |
            | 5,2,1     |                                | 79.8   | dc,ad,ab,ab,ab,ab          |
            | 5,2,1     | unrestricted opposite opposite | 159.8  | dc,ad,ab,ab,ab,bc,dc,ad,ab |
            | 5,3,4     |                                | 59.8   | dc,de,ef,ef,ef             |
            | 5,4,3     |                                | 159.8  | dc,de,ef,ef,ef,cf,dc,de,ef |

    # In the next scenarios the start is past the destination on the same road and may only
    # drive on, so the shortest way is to turn round at the next end of the road and come back.
    Scenario: Destination behind a start restricted by its curb
        Given a grid size of 100 meters
        Given the node map
            """
            a - - - e 2 1 b
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        When I route I should get
            | from | to | approaches            | route       | distance  |
            | 1    | 2  | curb unrestricted     | eb,eb,eb    | 300m +-1  |
            | 2    | 1  | unrestricted opposite | eb,eb,eb    | 300m +-1  |
            | 1    | 2  | unrestricted curb     | eb,ae,ae,eb | 1100m +-1 |

    Scenario: Destination behind a start restricted by the opposite side
        Given a grid size of 100 meters
        Given the node map
            """
            b 1 2 e - - - a
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        When I route I should get
            | from | to | approaches            | route       | distance  |
            | 1    | 2  | opposite unrestricted | eb,eb,eb    | 300m +-1  |
            | 2    | 1  | unrestricted curb     | eb,eb,eb    | 300m +-1  |
            | 1    | 2  | unrestricted opposite | eb,ae,ae,eb | 1100m +-1 |

    Scenario: Destination behind a start past the dead end of its road
        Given a grid size of 100 meters
        Given the node map
            """
            1 a 2 - - b
            """

        And the ways
            | nodes |
            | ab    |

        When I route I should get
            | from | to | approaches            | route | distance |
            | 1    | 2  | opposite unrestricted | ab,ab | 100m +-1 |

    Scenario: Destination behind a start restricted by its bearing
        Given a grid size of 100 meters
        Given the node map
            """
            a - - - e 2 1 b
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        When I route I should get
            | from | to | bearings       | route       | distance  |
            | 1    | 2  | 90,20 180,180  | eb,eb,eb    | 300m +-1  |
            | 2    | 1  | 180,180 270,20 | eb,eb,eb    | 300m +-1  |
            | 1    | 2  | 180,180 90,20  | eb,ae,ae,eb | 1100m +-1 |

    Scenario: Destination behind a start restricted by its bearing, mirrored
        Given a grid size of 100 meters
        Given the node map
            """
            b 1 2 e - - - a
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        When I route I should get
            | from | to | bearings       | route       | distance  |
            | 1    | 2  | 270,20 180,180 | eb,eb,eb    | 300m +-1  |
            | 2    | 1  | 180,180 90,20  | eb,eb,eb    | 300m +-1  |
            | 1    | 2  | 180,180 270,20 | eb,ae,ae,eb | 1100m +-1 |

    Scenario: Destination behind the start in a via route
        Given a grid size of 100 meters
        Given the node map
            """
            a - - - e 3 2 1 b
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        When I route I should get
            | waypoints | approaches                     | distance  |
            | 1,1,2     | unrestricted unrestricted curb | 1300m +-1 |

    Scenario: Destination behind the start in a via route, mirrored
        Given a grid size of 100 meters
        Given the node map
            """
            b 1 2 3 e - - - a
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        When I route I should get
            | waypoints | approaches                         | distance  |
            | 1,1,2     | unrestricted unrestricted opposite | 1300m +-1 |

    Scenario: [U-turns allowed] Destination behind the start in a via route
        Given a grid size of 100 meters
        Given the node map
            """
            a - - - e 3 2 1 b
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | continue_straight | false |

        When I route I should get
            | waypoints | approaches                     | distance  |
            | 1,1,2     | unrestricted unrestricted curb | 1300m +-1 |
            | 1,3,2     | curb unrestricted unrestricted | 500m +-1  |

    Scenario: [U-turns allowed] Destination behind the start in a via route, mirrored
        Given a grid size of 100 meters
        Given the node map
            """
            b 1 2 3 e - - - a
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | continue_straight | false |

        When I route I should get
            | waypoints | approaches                         | distance  |
            | 1,1,2     | unrestricted unrestricted opposite | 1300m +-1 |
            | 1,3,2     | opposite unrestricted unrestricted | 500m +-1  |

    Scenario: Table with the destination behind a start restricted by its curb
        Given a grid size of 100 meters
        Given the node map
            """
            a - - - e 2 1 b
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | approaches | curb;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1       | 2       |
            | 1 | 0       | 300 +-1 |
            | 2 | 100 +-1 | 0       |

        Given the query options
            | approaches | opposite;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1       | 2       |
            | 1 | 0       | 100 +-1 |
            | 2 | 300 +-1 | 0       |

    Scenario: Table with the destination behind a start restricted by its side, mirrored
        Given a grid size of 100 meters
        Given the node map
            """
            b 1 2 e - - - a
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | approaches | opposite;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1       | 2       |
            | 1 | 0       | 300 +-1 |
            | 2 | 100 +-1 | 0       |

        Given the query options
            | approaches | curb;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1       | 2       |
            | 1 | 0       | 100 +-1 |
            | 2 | 300 +-1 | 0       |

    Scenario: Table with a destination restricted to the curb behind the start
        Given a grid size of 100 meters
        Given the node map
            """
            a - - - e 2 1 b
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | approaches | unrestricted;curb |

        When I request a travel distance matrix I should get
            |   | 1       | 2        |
            | 1 | 0       | 1100 +-1 |
            | 2 | 100 +-1 | 0        |

    Scenario: Table with a destination restricted to its side behind the start, mirrored
        Given a grid size of 100 meters
        Given the node map
            """
            b 1 2 e - - - a
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | approaches | unrestricted;opposite |

        When I request a travel distance matrix I should get
            |   | 1       | 2        |
            | 1 | 0       | 1100 +-1 |
            | 2 | 100 +-1 | 0        |

    Scenario: Table durations with the destination behind the start
        Given a grid size of 100 meters
        Given the node map
            """
            a - - - e 2 1 b
            """

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | approaches | curb;unrestricted |

        When I request a travel time matrix I should get
            |   | 1       | 2        |
            | 1 | 0       | 50 +-1   |
            | 2 | 10 +-1  | 0        |

        Given the query options
            | approaches | opposite;unrestricted |

        When I request a travel time matrix I should get
            |   | 1       | 2        |
            | 1 | 0       | 10 +-1   |
            | 2 | 50 +-1  | 0        |

    # 1 and 2 are 0.5 m apart, so their weights on eb round to the same value. With a
    # restricted end, the cell from 1 to 2 still needs a forced step.
    Scenario: Table with the destination within one weight unit behind the start
        Given the node locations
            | node | lon       | lat |
            | a    | 1         | 1   |
            | e    | 1.0035933 | 1   |
            | b    | 1.0062882 | 1   |
            | 1    | 1.0053974 | 1   |
            | 2    | 1.0053929 | 1   |

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | approaches | curb;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1         | 2       |
            | 1 | 0         | 199 +-1 |
            | 2 | 0.4 +-0.1 | 0       |

        Given the query options
            | approaches | unrestricted;curb |

        When I request a travel distance matrix I should get
            |   | 1         | 2        |
            | 1 | 0         | 1201 +-1 |
            | 2 | 0.4 +-0.1 | 0        |

    Scenario: Table with the destination within one weight unit behind the start, mirrored
        Given the node locations
            | node | lon       | lat |
            | b    | 1         | 1   |
            | e    | 1.0026949 | 1   |
            | a    | 1.0062882 | 1   |
            | 1    | 1.0008908 | 1   |
            | 2    | 1.0008953 | 1   |

        And the ways
            | nodes |
            | ae    |
            | eb    |

        And the query options
            | approaches | opposite;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1         | 2       |
            | 1 | 0         | 199 +-1 |
            | 2 | 0.4 +-0.1 | 0       |

        Given the query options
            | approaches | unrestricted;opposite |

        When I request a travel distance matrix I should get
            |   | 1         | 2        |
            | 1 | 0         | 1201 +-1 |
            | 2 | 0.4 +-0.1 | 0        |

    # The same on a single road with a dead end at each end. Both U-turn edges join the
    # road's two nodes, so whichever of them CH ranks lower, some of these cells need a path
    # that a seed hides in the source search and others one it hides in the target search.
    Scenario: Table with the destination within one weight unit behind the start, one road
        Given the node locations
            | node | lon       | lat |
            | a    | 1         | 1   |
            | b    | 1.0062882 | 1   |
            | 1    | 1.0053974 | 1   |
            | 2    | 1.0053929 | 1   |

        And the ways
            | nodes |
            | ab    |

        And the query options
            | approaches | curb;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1         | 2       |
            | 1 | 0         | 199 +-1 |
            | 2 | 0.4 +-0.1 | 0       |

        Given the query options
            | approaches | unrestricted;curb |

        When I request a travel distance matrix I should get
            |   | 1         | 2        |
            | 1 | 0         | 1201 +-1 |
            | 2 | 0.4 +-0.1 | 0        |

        Given the query options
            | approaches | opposite;unrestricted |

        When I request a travel distance matrix I should get
            |   | 1       | 2         |
            | 1 | 0       | 0.4 +-0.1 |
            | 2 | 199 +-1 | 0         |

        Given the query options
            | approaches | unrestricted;opposite |

        When I request a travel distance matrix I should get
            |   | 1        | 2         |
            | 1 | 0        | 0.4 +-0.1 |
            | 2 | 1201 +-1 | 0         |
