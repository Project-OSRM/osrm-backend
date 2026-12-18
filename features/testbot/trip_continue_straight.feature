@routing @trip @testbot
Feature: Optimize trip directions at waypoints

    Background:
        Given the profile "testbot"
        Given a grid size of 100 meters

    Scenario Outline: A fixed-end trip can require continuation through its intermediate stop
        Given the query options
            | continue_straight | <continue_straight> |

        Given the node map
            """
            d       e

            a 1 3 2 b c
            """

        And the ways
            | nodes | highway |
            | ab    | primary |
            | bc    | primary |
            | be    | primary |
            | ed    | primary |
            | da    | primary |

        When I plan a trip I should get
            | waypoints | source | destination | roundtrip | status | durations  |
            | 1,2,3     | first  | last        | false     | Ok     | <duration> |

        Examples:
            | continue_straight | duration |
            | false             | 30 +-0.2 |
            | true              | 90 +-0.2 |

    Scenario Outline: NoTrips reports an input stop on a one-way spur
        Given the extract extra arguments "--small-component-size 1"
        Given the query options
            | continue_straight | true |

        Given the node map
            """
            a 1   3 b
                    2
                    4
                    c
            """

        And the ways
            | nodes | highway | oneway |
            | ab    | primary | no     |
            | bc    | primary | yes    |

        When I plan a trip I should get
            | waypoints | source | destination   | roundtrip   | status  | message                                                       |
            | 1,2,3     | first  | <destination> | <roundtrip> | NoTrips | No compatible visit for input stop indices 1 (zero-based).    |
            | 1,2,4,3   | first  | <destination> | <roundtrip> | NoTrips | No compatible visit for input stop indices 1, 2 (zero-based). |

        Examples:
            | destination | roundtrip |
            | last        | false     |
            | any         | true      |

    Scenario: Returning to the depot requires reversing at a pickup on a two-way road
        Given the extract extra arguments "--small-component-size 1"
        Given the node map
            """
                    d

            a 1 b 2 c

                f   e
            """

        And the ways
            | nodes | oneway |
            | ab    | no     |
            | bf    | no     |
            | bc    | no     |
            | dc    | yes    |
            | ce    | yes    |

        Given the query options
            | continue_straight | true |

        When I plan a trip I should get
            | waypoints | source | destination | roundtrip | status  | message                                                    |
            | 1,2       | first  | last        | false     | Ok      |                                                            |
            | 2,1       | first  | last        | false     | Ok      |                                                            |
            | 1,2,1     | first  | last        | false     | NoTrips | No compatible visit for input stop indices 1 (zero-based). |

        Given the query options
            | continue_straight | false |

        When I plan a trip I should get
            | waypoints | source | destination | roundtrip | status |
            | 1,2,1     | first  | last        | false     | Ok     |

    Scenario: An open trip can cross components in the direction of a one-way connection
        Given the extract extra arguments "--small-component-size 1"
        Given the query options
            | continue_straight | true |

        Given the node map
            """
            a 1 b   2   e 3 f

            d 4 c       h 5 g
            """

        And the ways
            | nodes | highway | oneway |
            | ab    | primary | no     |
            | bc    | primary | no     |
            | cd    | primary | no     |
            | da    | primary | no     |
            | be    | primary | yes    |
            | ef    | primary | no     |
            | fg    | primary | no     |
            | gh    | primary | no     |
            | he    | primary | no     |

        When I plan a trip I should get
            | waypoints | source | destination | roundtrip | status  | message                                                    |
            | 1,2,3     | first  | last        | false     | Ok      |                                                            |
            | 1,4,3     | first  | any         | false     | Ok      |                                                            |
            | 1,4,3     | any    | last        | false     | Ok      |                                                            |
            | 3,2,1     | first  | last        | false     | NoTrips | No trip visiting all destinations possible.                |
            | 3,1,5     | first  | last        | false     | NoTrips | No compatible visit for input stop indices 1 (zero-based). |
            | 3,1,5     | first  | any         | false     | NoTrips | No compatible visit for input stop indices 1 (zero-based). |
            | 1,3,4     | any    | last        | false     | NoTrips | No compatible visit for input stop indices 1 (zero-based). |

    Scenario: NoTrips uses the fixed endpoints to identify disconnected round-trip stops
        Given the extract extra arguments "--small-component-size 1"
        Given the query options
            | continue_straight | true |

        Given the node map
            """
            a 1 2 b

            c 3 4 d
            """

        And the ways
            | nodes | highway |
            | ab    | primary |
            | cd    | primary |

        When I plan a trip I should get
            | waypoints | source | destination | status  | message                                                     |
            | 1,3,2,4   | any    | any         | NoTrips | No trip visiting all destinations possible.                 |
            | 1,3,2,4   | first  | any         | NoTrips | No compatible visit for input stop indices 1, 3 (zero-based). |
            | 1,3,2,4   | any    | last        | NoTrips | No compatible visit for input stop indices 0, 2 (zero-based). |
            | 1,3,4,2   | first  | last        | NoTrips | No compatible visit for input stop indices 1, 2 (zero-based). |
            | 1,3,2,4   | first  | last        | NoTrips | No trip visiting all destinations possible.                 |

    Scenario: A directed return path depends on the request's excluded classes
        Given the query options
            | continue_straight | true |

        Given the node map
            """
            a 1   2 b

            d 4   3 c
            """

        And the ways
            | nodes | highway  | oneway |
            | ab    | primary  | yes    |
            | bc    | motorway | yes    |
            | cd    | primary  | yes    |
            | da    | primary  | yes    |

        When I plan a trip I should get
            | waypoints | status |
            | 1,2,3,4   | Ok     |

        Given the query options
            | continue_straight | true     |
            | exclude           | motorway |

        When I plan a trip I should get
            | waypoints | status  | message                                                           |
            | 1,2,3,4   | NoTrips | No compatible visit for input stop indices 0, 1, 2, 3 (zero-based). |
            | 1,3,1     | NoTrips | No compatible visit for input stop indices 1 (zero-based).         |
            | 1,1       | Ok      |                                                                   |

    @no_datastore
    Scenario: A junction snap can exceed the directional state limit
        Given the data load extra arguments "--max-trip-size 3"
        Given the query options
            | continue_straight | true |

        Given the node map
            """
                c

            a   b   d

                e
            """

        And the ways
            | nodes |
            | ab    |
            | bc    |
            | bd    |
            | be    |

        When I plan a trip I should get
            | waypoints | status | message                            |
            | b,d,b     | TooBig | Too many directional trip states. |

    Scenario: A round trip limits tied directional states relative to the stop count
        Given the query options
            | continue_straight | true |

        Given the node map
            """
            a   c   d

            e   b   f

            g   h   i
            """

        And the ways
            | nodes |
            | ab    |
            | cb    |
            | db    |
            | eb    |
            | fb    |
            | gb    |
            | hb    |
            | ib    |

        When I plan a trip I should get
            | waypoints | status | message                            |
            | b,b       | TooBig | Too many directional trip states. |
