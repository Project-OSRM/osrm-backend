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

    # 1 may only set off west and 2, also only west, is further east on the same road w4.
    # The shortest route turns round at the dead ends of w2 and w3 (313.3 s) and is found
    # as a self-loop. Its bound used to be the loop alone, so a longer route over w5 and w7
    # (322.3 s) replaced it as the first route.
    Scenario: Alternatives keep a shortest route that loops back onto the start's road
        Given the node locations
            | node | lat       | lon       |
            | b    | 0.9998848 | 1.0013200 |
            | c    | 0.9999232 | 1.0028782 |
            | e    | 1.0015094 | 1.0012604 |
            | f    | 1.0015072 | 1.0028339 |
            | h    | 1.0028107 | 1.0016221 |
            | i    | 1.0026989 | 1.0028288 |
            | j    | 1.0014787 | 1.0020795 |
            | k    | 1.0021681 | 1.0014145 |
            | 1    | 1.0014703 | 1.0020270 |
            | 2    | 1.0014845 | 1.0024727 |

        And the ways
            | nodes | highway   | name |
            | be    | tertiary  | w2   |
            | cf    | tertiary  | w3   |
            | ejf   | secondary | w4   |
            | ekh   | tertiary  | w5   |
            | hi    | primary   | w7   |

        And the query options
            | alternatives | true |

        When I route I should get
            | from | to | approaches        | route                | weight |
            | 1    | 2  | opposite opposite | w4,w2,w2,w4,w3,w3,w4 | 313.3  |

    # 1 may only set off towards b and 2 is behind it on the same road
    Scenario: Turn round at the next dead end when alternatives are requested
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
            | alternatives | true |

        When I route I should get
            | from | to | approaches            | route    | distance | alternative |
            | 1    | 2  | curb unrestricted     | eb,eb,eb | 300m +-1 |             |
            | 2    | 1  | unrestricted opposite | eb,eb,eb | 300m +-1 |             |

    # The same, mirrored
    Scenario: Turn round at the next dead end when alternatives are requested, mirrored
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
            | alternatives | true |

        When I route I should get
            | from | to | approaches            | route    | distance | alternative |
            | 1    | 2  | opposite unrestricted | eb,eb,eb | 300m +-1 |             |
            | 2    | 1  | unrestricted curb     | eb,eb,eb | 300m +-1 |             |
