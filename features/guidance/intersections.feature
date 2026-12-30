@routing  @guidance @intersections
Feature: Intersections Data

    Background:
        Given the profile "car"
        Given a grid size of 10 meters

    Scenario: Passing Three Way South
        Given the node map
            """
            a   b   c
                d
            """

        And the ways
            | nodes  | name    |
            | ab     | through |
            | bc     | through |
            | bd     | corner  |

       When I route I should get
            | waypoints | route           | intersections                               |
            | a,c       | through,through | true:90,true:90 true:180 false:270;true:270 |

    Scenario: Passing Three Way North
        Given the node map
            """
                d
            a   b   c
            """

        And the ways
            | nodes  | name    |
            | ab     | through |
            | bc     | through |
            | bd     | corner  |

       When I route I should get
            | waypoints | route           | intersections                             |
            | a,c       | through,through | true:90,true:0 true:90 false:270;true:270 |

    Scenario: Passing Oneway Street In
        Given the node map
            """
                d
            a   b   c
            """

        And the ways
            | nodes  | name    | oneway |
            | ab     | through | no     |
            | bc     | through | no     |
            | db     | corner  | yes    |

       When I route I should get
            | waypoints | route           | intersections                              |
            | a,c       | through,through | true:90,false:0 true:90 false:270;true:270 |

    Scenario: Passing Oneway Street Out
        Given the node map
            """
                d
            a   b   c
            """

        And the ways
            | nodes  | name    | oneway |
            | ab     | through | no     |
            | bc     | through | no     |
            | bd     | corner  | yes    |

       When I route I should get
            | waypoints | route           | intersections                             |
            | a,c       | through,through | true:90,true:0 true:90 false:270;true:270 |

    Scenario: Passing Two Intersections
        Given the node map
            """
                e
            a   b   c   d
                    f
            """

        And the ways
            | nodes  | name    |
            | ab     | through |
            | bc     | through |
            | cd     | through |
            | be     | corner  |
            | cf     | corner  |

       When I route I should get
            | waypoints | route           | intersections                                                        |
            | a,d       | through,through | true:90,true:0 true:90 false:270,true:90 true:180 false:270;true:270 |

    Scenario: Intersection intervals keep signal and turn costs when directions are combined
        Given the node locations
            | node | lat      | lon      |
            | a    | 1.0      | 1.0      |
            | b    | 1.0      | 1.001    |
            | c    | 1.0      | 1.003    |
            | d    | 1.0      | 1.006    |
            | e    | 1.001    | 1.001    |
            | f    | 0.999    | 1.003    |
            | g    | 1.001    | 1.006    |
            | h    | 1.0      | 1.007    |
            | 1    | 1.0      | 1.005995 |
            | 2    | 1.000005 | 1.006    |

        And the nodes
            | node | highway         |
            | b    | traffic_signals |

        And the ways
            | nodes | highway   | name  | toll |
            | ab    | primary   | Main  |      |
            | bc    | primary   | Main  | yes  |
            | cdh   | primary   | Main  |      |
            | be    | secondary | North |      |
            | cf    | secondary | South |      |
            | dg    | secondary | West  |      |

        When I route I should get
            | waypoints | route          | intersection_distances    | intersection_durations |
            | a,g       | Main,West,West | 111.3,222.6,333.9;110.6;0 | 8.2,12.3,25.8;7.2;0    |
            | 1,g       | West,West      | 111.1;0                   | 14.6;0                 |
            | a,2       | Main,Main      | 111.3,222.6,333.9;0.6     | 8.2,12.3,25.8;0        |

    Scenario: Passing Two Intersections, Collapsing
        Given the node map
            """
                e
            a   b   c   d
                    f
            """

        And the ways
            | nodes  | name          |
            | ab     | through       |
            | bc     | throughbridge |
            | cd     | through       |
            | be     | corner        |
            | cf     | corner        |

       When I route I should get
            | waypoints | route                        | intersections                                                        |
            | a,d       | through,through              | true:90,true:0 true:90 false:270,true:90 true:180 false:270;true:270 |
            | f,a       | corner,throughbridge,through | true:0;true:90 false:180 true:270,true:0 false:90 true:270;true:90   |

    Scenario: Roundabouts
        Given the node map
            """
                    e

                    a
                  1   4

            f   b       d   h

                  2   3
                    c

                    g
            """

        And the ways
            | nodes | junction   |
            | abcda | roundabout |
            | ea    |            |
            | fb    |            |
            | gc    |            |
            | hd    |            |

        When I route I should get
            | waypoints | route          | intersections                                                                                                                 |
            | e,f       | ea,fb,fb,fb    | true:180;false:0 false:150 true:210;false:30 true:150 true:270;true:90                                                        |
            | e,g       | ea,gc,gc,gc    | true:180;false:0 false:150 true:210,false:30 true:150 true:270;true:30 true:180 false:330;true:0                              |
            | e,h       | ea,hd,hd,hd    | true:180;false:0 false:150 true:210,false:30 true:150 true:270,true:30 true:180 false:330;true:90 false:210 true:330;true:270 |
            | e,2       | ea,abcda,abcda | true:180;false:0 false:150 true:210,false:30 true:150 true:270;true:327 +-1                                                   |
            | 1,g       | abcda,gc,gc    | true:214,false:30 true:150 true:270;true:30 true:180 false:330;true:0                                                         |
            | 1,3       | abcda,abcda    | true:214,false:30 true:150 true:270,true:30 true:180 false:330;true:214                                                       |
