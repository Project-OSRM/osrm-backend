@routing @guidance @car
Feature: Exit numbers on junction nodes

    Background:
        Given the profile "car"
        Given a grid size of 10 meters

    Scenario Outline: An at-grade exit from a trunk road
        Given the node map
            """
                    c
                    |
            d-------b
                    |
                    a
            """

        And the nodes
            | node | highway   | ref   |
            | b    | <highway> | <ref> |

        And the ways
            | nodes  | highway   | name     | oneway | junction:ref |
            | abc    | trunk     | Main     | yes    |              |
            | <side> | secondary | Farragut | no     | <way_ref>    |

        When I route I should get
            | waypoints | route                  | turns                   | exits   |
            | a,d       | Main,Farragut,Farragut | depart,turn left,arrive | <exits> |
            | a,c       | Main,Main              | depart,arrive           | ,       |
            | d,c       | Farragut,Main,Main     | depart,turn left,arrive | <back>  |

        Examples:
            | highway                           | ref     | side | way_ref | exits    | back  |
            | motorway_junction                 | 12      | bd   |         | ,12,12   | ,,    |
            | motorway_junction                 | 12A     | db   |         | ,12A,12A | ,,    |
            | traffic_signals;motorway_junction | 12      | bd   |         | ,12,12   | ,,    |
            | motorway_junction;traffic_signals | 12      | db   |         | ,12,12   | ,,    |
            | traffic_signals                   | 12      | bd   |         | ,,       | ,,    |
            | motorway_junction                 |         | bd   |         | ,,       | ,,    |
            | motorway_junction                 | 12A;12B | bd   |         | ,,       | ,,    |
            | motorway_junction                 | 12      | bd   | 12B     | ,12B,12B | 12B,, |

    Scenario: A junction reference cannot distinguish two branches
        Given the node map
            """
                    c
                    |
            d-------b-------e
                    |
                    a
            """

        And the nodes
            | node | highway           | ref |
            | b    | motorway_junction | 12  |

        And the ways
            | nodes | highway   | name | oneway |
            | abc   | trunk     | Main | yes    |
            | bd    | secondary | West | no     |
            | be    | secondary | East | no     |

        When I route I should get
            | waypoints | route          | turns                    | exits |
            | a,d       | Main,West,West | depart,turn left,arrive  | ,,    |
            | a,e       | Main,East,East | depart,turn right,arrive | ,,    |

    Scenario: A one-way ramp keeps its name, reference and destination
        Given the node map
            """
            a . . b . c . . d
                    ` e . . f
            """

        And the nodes
            | node | highway           | ref |
            | b    | motorway_junction | 12A |

        And the ways
            | nodes | highway       | name | oneway | ref | destination |
            | abcd  | motorway      | Main | yes    | A1  |             |
            | eb    | motorway_link | Ramp | -1     | B2  | Albany      |
            | ef    | motorway_link | Ramp | yes    | B2  |             |

        When I route I should get
            | waypoints | route          | turns                               | ref      | destinations | exits |
            | a,f       | Main,Ramp,Ramp | depart,off ramp slight right,arrive | A1,B2,B2 | ,Albany,     | ,12A, |
            | a,d       | Main,Main      | depart,arrive                       | A1,A1    | ,            | ,     |

    Scenario Outline: An exit requires a continuing major road
        Given the node map
            """
                    c
                    |
            d-------b
                    |
                    a
            """

        And the nodes
            | node | highway           | ref |
            | b    | motorway_junction | 12  |

        And the ways
            | nodes | highway  | name     | oneway      |
            | ab    | <first>  | Main     | yes         |
            | bc    | <second> | Main     | <direction> |
            | bd    | tertiary | Farragut | no          |

        When I route I should get
            | waypoints | exits |
            | a,d       | ,,    |

        Examples:
            | first   | second  | direction |
            | primary | primary | yes       |
            | trunk   | primary | yes       |
            | trunk   | trunk   | -1        |

    Scenario: The exit belongs only to the outgoing section of the side road
        Given the node map
            """
                    f       c
                    |       |
            e-------d-------b
                            |
                            a
            """

        And the nodes
            | node | highway           | ref |
            | b    | motorway_junction | 12  |

        And the ways
            | nodes | highway     | name     | oneway |
            | abc   | trunk       | Main     | yes    |
            | bde   | secondary   | Farragut | no     |
            | df    | residential | Side     | no     |

        When I route I should get
            | waypoints | route                  | turns                          | exits |
            | a,e       | Main,Farragut,Farragut | depart,turn left,arrive        | ,12,  |
            | d,e       | Farragut,Farragut      | depart,arrive                  | ,     |
            | e,c       | Farragut,Main,Main     | depart,end of road left,arrive | ,,    |

    Scenario: The exit survives compression with the next way's turn lanes
        Given the node map
            """
                    c       g
                    |       |
                    b---d---e---f
                    |
                    a
            """

        And the nodes
            | node | highway           | ref |
            | b    | motorway_junction | 12  |

        And the ways
            | nodes | highway   | name     | oneway | turn:lanes     |
            | abc   | trunk     | Main     | yes    |                |
            | bd    | secondary | Farragut | yes    |                |
            | de    | secondary | Farragut | yes    | left\|through  |
            | ef    | secondary | Farragut | yes    |                |
            | eg    | secondary | Side     | yes    |                |

        When I route I should get
            | waypoints | route                   | exits | lanes                       |
            | a,g       | Main,Farragut,Side,Side | ,12,, | ,,left:true straight:false, |
