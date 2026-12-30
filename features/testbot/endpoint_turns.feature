@routing @testbot
Feature: Turning back to a waypoint on the same road

    Background:
        Given the profile "testbot"
        And a grid size of 100 meters
        And the node map
            """
            a - - - - 2 1 b
            """
        And the ways
            | nodes |
            | ab    |

    # Whichever direction is contracted first, one of these turns is only
    # visible to the search that starts at the unrestricted waypoint.
    Scenario: Freeing one bearing admits the shorter of the two legal routes
        When I route I should get
            | from | to | bearings | distance  |
            | 1    | 2  | 90 90    | 1300m +-1 |
            | 1    | 2  | 90 270   | 300m +-1  |
            | 1    | 2  | 90 *     | 300m +-1  |
            | 1    | 2  | * 90     | 1100m +-1 |
            | 2    | 1  | 270 *    | 1100m +-1 |
            | 2    | 1  | * 270    | 300m +-1  |
            | 1    | 2  | * *      | 100m +-1  |

    Scenario: Asking for an alternative preserves the turn at the nearer end
        Given the query options
            | alternatives | true |
        When I route I should get
            | from | to | approaches            | distance | alternative |
            | 1    | 2  | curb unrestricted     | 300m +-1 |             |
            | 2    | 1  | unrestricted opposite | 300m +-1 |             |

    Scenario: Via legs respect both the approach and the direction at the via point
        When I route I should get
            | waypoints | approaches                     | distance |
            | 1,2,a     | curb unrestricted unrestricted | 800m +-1 |
        Given the query options
            | continue_straight | false |
        When I route I should get
            | waypoints | approaches                     | distance |
            | 1,2,b     | curb unrestricted unrestricted | 500m +-1 |

    Scenario: The table and the legs of a round trip use the same turns
        Given the query options
            | approaches | curb;unrestricted |
        When I request a travel distance matrix I should get
            |   | 1       | 2       |
            | 1 | 0       | 300 +-1 |
            | 2 | 100 +-1 | 0       |
        When I plan a trip I should get
            | waypoints | distance |
            | 1,2       | 400 +-1  |
        Given the query options
            | approaches | unrestricted;curb |
        When I request a travel distance matrix I should get
            |   | 1       | 2        |
            | 1 | 0       | 1100 +-1 |
            | 2 | 100 +-1 | 0        |
