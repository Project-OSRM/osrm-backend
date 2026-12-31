@routing @car
Feature: Direction on a segment when both waypoint weights round to the same value

    Background:
        Given the profile "car"
        And the node locations
            | node | lon       | lat |
            | a    | 1         | 1   |
            | e    | 1.0035933 | 1   |
            | b    | 1.0062882 | 1   |
            | 1    | 1.005390  | 1   |
            | 2    | 1.005385  | 1   |
        And the ways
            | nodes | highway |
            | ae    | primary |
            | eb    | primary |

    Scenario: The order of the points determines whether a loop is required
        When I route I should get
            | from | to | bearings | distance    |
            | 1    | 2  | 90 90    | 1399m +-1   |
            | 2    | 1  | 270 270  | 1399m +-1   |
            | 1    | 2  | 270 270  | 0.6m +-0.1  |
            | 2    | 1  | 90 90    | 0.6m +-0.1  |
            | 1    | 1  | 90 90    | 0m          |

    Scenario: Alternatives also respect the order of the points
        Given the query options
            | alternatives | true |
        When I route I should get
            | from | to | bearings | distance  |
            | 1    | 2  | 90 90    | 1399m +-1 |
            | 2    | 1  | 270 270  | 1399m +-1 |

    Scenario: Allowing U-turns at waypoints still respects their bearings
        Given the query options
            | continue_straight | false |
        When I route I should get
            | waypoints | bearings | distance  |
            | 1,2,b     | 90 90 *  | 1500m +-1 |

    Scenario: A U-turn at the near end is enough when arrival is unrestricted
        When I route I should get
            | from | to | bearings | distance    |
            | 1    | 2  | 90 *     | 200.5m +-1  |
            | 1    | 2  | 90 270   | 200.5m +-1  |

    Scenario: Requesting alternatives preserves the shortest U-turn
        Given the query options
            | alternatives | true |
        When I route I should get
            | from | to | bearings | distance   |
            | 1    | 2  | 90 *     | 200.5m +-1 |
