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
