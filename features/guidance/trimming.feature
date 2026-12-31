@routing  @guidance @post-processing
Feature: General Post-Processing related features

    Background:
        Given the profile "car"
        Given a grid size of 0.1 meters

    # this testcase used to crash geometry generation (at that time handled during intersection generation)
    Scenario: Regression Test 2754 
        Given the node map
            """
            a b c d e






























                    f g h i j
            """

        And the ways
            | nodes |
            | abcde |
            | ef    |
            | fghij |

        When I route I should get
            | waypoints | route |
            | a,j       | ef,ef |

    Scenario: A turn within a metre of departure keeps the approach distance and geometry
        Given the node locations
            | node | lat       | lon       |
            | a    | 1.0       | 1.0       |
            | b    | 1.0       | 1.0026949 |
            | n    | 1.0026949 | 1.0026949 |
            | e    | 1.0       | 1.0053898 |
            | 1    | 1.0       | 1.0026904 |
            | 2    | 1.0018    | 1.0026949 |
            | 3    | 1.000005  | 1.0026949 |

        And the ways
            | nodes |
            | ab    |
            | bn    |
            | be    |

        And the query options
            | annotations | nodes |

        When I route I should get
            | waypoints | bearings   | route | turns         | distance | distances | a:nodes |
            | 1,2       | 90,10 0,10 | bn,bn | depart,arrive | 199.6m   | 199.6m,0m | abn     |
            | 1,3       | 90,10 0,10 | bn,bn | depart,arrive | 1.1m     | 1.1m,0m   | abn     |
            | b,2       | 90,10 0,10 | bn,bn | depart,arrive | 199m     | 199m,0m   | bn      |
            | 1,b       | 90,10 0,10 | bn,bn | depart,arrive | 0.6m     | 0.6m,0m   | abn     |

    Scenario: A repeated departure coordinate is removed without losing the next turn
        Given a grid size of 50 meters
        And the node map
            """
            a b
              c d
              e
            """

        And the ways
            | nodes |
            | abc   |
            | cd    |
            | ce    |

        And the query options
            | annotations | nodes |

        When I route I should get
            | waypoints | bearings    | route     | distances   | a:nodes |
            | b,d       | 90,10 90,10 | abc,cd,cd | 50m,50m,0m  | bcd     |
            | a,d       | 90,10 90,10 | abc,cd,cd | 100m,50m,0m | abcd    |

    Scenario: A sub-metre leg on one road keeps both departure and arrival
        Given the node locations
            | node | lat      | lon   |
            | a    | 1.0      | 1.0   |
            | b    | 1.0      | 1.001 |
            | c    | 0.999995 | 1.001 |

        And the ways
            | nodes |
            | abc   |

        When I route I should get
            | waypoints | bearings     | route   | turns         | distances |
            | b,c       | 90,10 180,10 | abc,abc | depart,arrive | 0.6m,0m   |
