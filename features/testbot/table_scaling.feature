@matrix @testbot
Feature: Table duration scaling

    Background:
        Given the profile "testbot"
        And the extract extra arguments "--small-component-size 1"
        And the partition extra arguments "--small-component-size 1 --max-cell-sizes 2,4,8,16"
        And the node locations
            | node | lon   | lat   |
            | a    | 0     | 0     |
            | b    | 0.002 | 0     |
            | c    | 0     | 0.009 |
            | d    | 0.002 | 0.009 |
        And the ways
            | nodes | highway | duration |
            | ab    | primary | 00:00:10 |
            | cd    | primary | 00:00:10 |

    Scenario Outline: Scale routed and fallback cells <case>
        When I request /table/v1/testbot/0,0;0.002,0;0,0.009?sources=0&annotations=duration,distance&skip_waypoints=true&fallback_speed=9.95&scale_factor=<scale>
        Then the JSON response should be
            """
            {
                "code": "Ok",
                "durations": [[0, <routed>, <fallback>]],
                "distances": [[0, 222.6, 995.2]],
                "fallback_speed_cells": [[0, 2]]
            }
            """

        # The unscaled routed and fallback durations are 100 and 1000 deciseconds.
        # 2147483647 deciseconds is reserved for unreachable cells.
        Examples:
            | case                              | scale       | routed      | fallback    |
            | without changing the duration     | 1           | 10          | 100         |
            | up                                | 2           | 20          | 200         |
            | down                              | 0.25        | 2.5         | 25          |
            | below half a decisecond           | 0.0004      | 0           | 0           |
            | at half a decisecond of fallback  | 0.0005      | 0           | 0.1         |
            | at half a decisecond of routing   | 0.005       | 0.1         | 0.5         |
            | one decisecond below fallback cap | 2147483.645 | 21474836.5  | 214748364.5 |
            | exactly at the fallback cap       | 2147483.646 | 21474836.5  | 214748364.6 |
            | at the fallback sentinel          | 2147483.647 | 21474836.5  | 214748364.6 |
            | above the fallback sentinel       | 2147483.648 | 21474836.5  | 214748364.6 |
            | one decisecond below routed cap   | 21474836.45 | 214748364.5 | 214748364.6 |
            | exactly at the routed cap         | 21474836.46 | 214748364.6 | 214748364.6 |
            | at the routed sentinel            | 21474836.47 | 214748364.6 | 214748364.6 |
            | above the routed sentinel         | 21474836.48 | 214748364.6 | 214748364.6 |

    Scenario Outline: Scale a fallback estimate <case>
        When I request /table/v1/testbot/0,0;0,0.009?annotations=duration&skip_waypoints=true&fallback_speed=<speed>&scale_factor=<scale>
        Then the JSON response should be
            """
            {
                "code": "Ok",
                "durations": [[0, <duration>], [<duration>, 0]],
                "fallback_speed_cells": [[0, 1], [1, 0]]
            }
            """

        Examples:
            | case                                 | speed    | scale | duration    |
            | after truncating to deciseconds      | 5        | 2     | 398         |
            | that exceeds the cap without scaling | 0.000001 | 1     | 214748364.6 |
            | back below the cap                   | 0.000001 | 0.1   | 99516848.4  |
            | up while staying below the cap       | 0.000005 | 1.05  | 208985381.6 |

    Scenario Outline: Scale a fallback whose unscaled quotient overflows double <case>
        When I POST to /table/v1/testbot with body
            """
            {
                "coordinates": [[0, 0], [0, 0.009]],
                "fallback_speed": 1e-305,
                "scale_factor": <scale>,
                "skip_waypoints": true
            }
            """
        Then the JSON response should be
            """
            {
                "code": "Ok",
                "durations": [[0, <duration>], [<duration>, 0]],
                "fallback_speed_cells": [[0, 1], [1, 0]]
            }
            """

        Examples:
            | case                          | scale  | duration    |
            | with partial cancellation     | 1e-306 | 99.5        |
            | with complete cancellation    | 1e-305 | 995.2       |
            | with a factor twice the speed | 2e-305 | 1990.3      |
            | with a result still above cap | 1e-290 | 214748364.6 |

    Scenario: A scaled product that exceeds double still caps and zeros remain zero
        When I POST to /table/v1/testbot with body
            """
            {
                "coordinates": [[0, 0], [0.002, 0], [0, 0.009]],
                "sources": [0],
                "fallback_speed": 9.95,
                "scale_factor": 1e308,
                "skip_waypoints": true
            }
            """
        Then the JSON response should be
            """
            {
                "code": "Ok",
                "durations": [[0, 214748364.6, 214748364.6]],
                "fallback_speed_cells": [[0, 2]]
            }
            """

    Scenario: Distances are unchanged in a distance-only request
        When I request /table/v1/testbot/0,0;0.002,0;0,0.009?sources=0&annotations=distance&skip_waypoints=true&fallback_speed=9.95&scale_factor=2
        Then the JSON response should be
            """
            {"code": "Ok", "distances": [[0, 222.6, 995.2]], "fallback_speed_cells": [[0, 2]]}
            """

    Scenario Outline: Scale a fallback estimated from <coordinate_type> coordinates
        When I request /table/v1/testbot/0,0;0,0.01?annotations=duration,distance&skip_waypoints=true&fallback_speed=5&scale_factor=2&fallback_coordinate=<coordinate_type>
        Then the JSON response should be
            """
            {
                "code": "Ok",
                "durations": [[0, <duration>], [<duration>, 0]],
                "distances": [[0, <distance>], [<distance>, 0]],
                "fallback_speed_cells": [[0, 1], [1, 0]]
            }
            """

        Examples:
            | coordinate_type | distance | duration |
            | input           | 1105.7   | 442.2    |
            | snapped         | 995.2    | 398      |

    Scenario: Scaling preserves unreachable cells when fallback is disabled
        Given the query options
            | scale_factor | 2 |
        When I request a travel time matrix I should get
            |   | c | d  | a |
            | c | 0 | 20 |   |
        And I request a travel time matrix with flatbuffers I should get
            |   | c | d  | a  |
            | c | 0 | 20 | -1 |

    Scenario: FlatBuffers keeps capped cells reachable
        Given the query options
            | fallback_speed | 9.95        |
            | scale_factor   | 21474836.47 |
        When I request a travel time matrix with flatbuffers I should get
            |   | c | d               | a               |
            | c | 0 | 214748364.6 +-4 | 214748364.6 +-4 |

    Scenario Outline: Reject an invalid scale factor in GET
        When I request /table/v1/testbot/0,0;0.002,0?scale_factor=<scale>
        Then status code should be <code>

        Examples:
            | scale | code           |
            | 0     | InvalidOptions |
            | -1    | InvalidOptions |
            | nan   | InvalidQuery   |
            | inf   | InvalidQuery   |

    Scenario Outline: Reject an invalid scale factor in POST
        When I POST to /table/v1/testbot with body
            """
            {"coordinates": [[0, 0], [0.002, 0]], "scale_factor": <scale>}
            """
        Then status code should be <code>

        Examples:
            | scale | code           |
            | 0     | InvalidOptions |
            | -1    | InvalidOptions |
            | "2"   | InvalidQuery   |
            | null  | InvalidQuery   |
