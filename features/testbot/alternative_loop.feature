@routing @testbot @alternative
Feature: Alternative route

    Background:
        Given the profile "testbot"
        Given a grid size of 200 meters

    Scenario: Alternative Loop Paths
        Given the node map
            """
            a 2 1 b
            7     4
            8     3
            c 5 6 d
            """

        And the ways
            | nodes | oneway |
            | ab    | yes    |
            | bd    | yes    |
            | dc    | yes    |
            | ca    | yes    |

        And the query options
            | alternatives | true |

        When I route I should get
            | from | to | route             | alternative |
            | 1    | 2  | ab,bd,dc,ca,ab,ab |             |
            | 3    | 4  | bd,dc,ca,ab,bd,bd |             |
            | 5    | 6  | dc,ca,ab,bd,dc,dc |             |
            | 7    | 8  | ca,ab,bd,dc,ca,ca |             |


    Scenario: Alternative loop paths on a single node with an asymmetric circle
        Given a grid size of 10 meters

        Given the node map
            """
              a b  c
            l       d
            k       e
            j       f
              i h g
            """

        And the nodes
            | node | barrier |
            | i    | bollard |

        And the ways
            | nodes   | oneway |
            | abcdefg | no     |
            | ghijkla | no     |

        And the query options
            | alternatives | true |

        When I route I should get
            | from | to | route           | alternative     | weight |
            | a    | g  | ghijkla,ghijkla | abcdefg,abcdefg |    6.8 |

    Scenario: No alternative that only turns round at the dead end of a single node
        Given a grid size of 400 meters

        Given the node map
            """
            c
            a 1       b
            d
            """

        And the ways
            | nodes |
            | cad   |
            | ab    |

        And the query options
            | alternatives | true |

        # 1 may only set off towards b, so the route runs along ab and nothing else.
        # Turning round at the dead end and arriving at b from the other side is the
        # same route with a U-turn added, not an alternative.
        When I route I should get
            | from | to | bearings | route | distance | alternative |
            | 1    | b  | 90 *     | ab,ab | 1600m    |             |

    # Keep the southern loop outside the stretch limit so any alternative
    # would just rediscover the primary route via the forced endpoint.
    Scenario: A loop back onto a one-way road is not its own alternative
        Given the node map
            """
              b c d
            a 2 k 1   z
              | |   |
              | |   |
              g h i j
            """
        And the partition extra arguments "--small-component-size 1 --max-cell-sizes 2,4,8,16"
        And the ways
            | nodes | oneway |
            | za    | yes    |
            | ab    |        |
            | bc    |        |
            | cd    |        |
            | dz    |        |
            | ag    |        |
            | gh    |        |
            | ck    |        |
            | kh    |        |
            | hi    |        |
            | ij    |        |
            | jz    |        |
        And the query options
            | alternatives | true |
        When I route I should get
            | from | to | route                | alternative |
            | 2    | 1  | za,ab,bc,cd,dz,za,za |             |

    @no_mld
    Scenario: A forced endpoint can lead to a loop exactly at the CH stretch limit
        # Turning back at b costs 32 seconds. Going around b-c-a costs 36.8.
        Given the node locations
            | node | lon       | lat       |
            | a    | 1         | 1         |
            | b    | 1.0019763 | 1         |
            | c    | 1.0009881 | 0.9997305 |
            | 1    | 1.001797  | 1         |
            | 2    | 1.001078  | 1         |
        And the ways
            | nodes | oneway |
            | ab    |        |
            | bc    | yes    |
            | ca    | yes    |
        And the query options
            | alternatives | true |
        When I route I should get
            | from | to | approaches        | weight | route    | alternative    |
            | 1    | 2  | curb unrestricted | 32     | ab,ab,ab | ab,bc,ca,ab,ab |

    Scenario: A one-way road with no way back
        Given the node map
            """
            a 2 1 b
            """
        And the ways
            | nodes | oneway |
            | ab    | yes    |
        And the query options
            | alternatives | true |
        When I route I should get
            | from | to | code    | alternative |
            | 1    | 2  | NoRoute |             |
            | 2    | 1  | Ok      |             |
