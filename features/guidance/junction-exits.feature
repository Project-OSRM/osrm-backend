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

    Scenario Outline: A junction reference cannot distinguish two branches
        Given the profile file "car" initialized with
        """
        profile.signal_exit_refs = { [101] = "12" }
        """
        And the node map
            """
                    c
                    |
            d-------b-------e
                    |
                    a
            """

        And the nodes
            | node | id  | highway   | ref |
            | b    | 101 | <highway> | 12  |

        And the ways
            | nodes | highway   | name | oneway |
            | abc   | <main>    | Main | yes    |
            | bd    | secondary | West | no     |
            | be    | secondary | East | no     |

        When I route I should get
            | waypoints | route          | turns                    | exits |
            | a,d       | Main,West,West | depart,turn left,arrive  | ,,    |
            | a,e       | Main,East,East | depart,turn right,arrive | ,,    |

        Examples:
            | main    | highway           |
            | trunk   | motorway_junction |
            | primary | traffic_signals   |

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
            | first     | second    | direction |
            | secondary | secondary | yes       |
            | trunk     | primary   | yes       |
            | trunk     | trunk     | -1        |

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

    Scenario: A numbered node on a footway is missing from the car graph
        Given the node map
            """
                    c   x
                    |   |
            d-------b   y
                    |
                    a
            """

        And the nodes
            | node | highway           | ref |
            | x    | motorway_junction | 11  |
            | b    | motorway_junction | 12  |

        And the ways
            | nodes | highway   | name     | oneway |
            | abc   | trunk     | Main     | yes    |
            | bd    | secondary | Farragut | no     |
            | xy    | footway   | Path     | no     |

        When I route I should get
            | waypoints | route                  | exits  |
            | a,d       | Main,Farragut,Farragut | ,12,12 |
            | a,c       | Main,Main              | ,      |

    Scenario Outline: A number on a circular junction does not label the side road
        Given the node map
            """
                    d
                    |
            f---c---b---a---g
                  \   /
                    e
            """

        And the nodes
            | node | highway           | ref |
            | b    | motorway_junction | 12  |

        And the ways
            | nodes | highway   | junction   | oneway |
            | abcea | trunk     | <junction> | yes    |
            | bd    | secondary |            | no     |
            | fc    | secondary |            | no     |
            | ga    | secondary |            | no     |

        When I route I should get
            | waypoints | exits |
            | g,d       | ,,,   |

        Examples:
            | junction   |
            | roundabout |
            | circular   |

    Scenario Outline: A primary road can carry an exit or be the exit from a trunk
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
            | b    | motorway_junction | 4   |

        And the ways
            | nodes | highway | name  | oneway |
            | abc   | <main>  | Main  | yes    |
            | bd    | <side>  | Side  | no     |

        When I route I should get
            | waypoints | route          | exits   |
            | a,d       | Main,Side,Side | <exits> |
            | a,c       | Main,Main      | ,       |
            | d,c       | Side,Main,Main | ,,      |

        Examples:
            | main    | side      | exits |
            | primary | secondary | ,4,4  |
            | trunk   | primary   | ,4,4  |
            | primary | primary   | ,,    |

    Scenario Outline: A numbered signal on a divided road only labels the exit turn
        Given the profile file "car" initialized with
        """
        profile.signal_exit_refs = { [101] = "12" }
        """
        And the node map
            """
                    c f
                    | |
                    | |
            g-------b-e
                    | |
                    | |
                    a d
            """

        And the nodes
            | node | id   | highway   | ref   |
            | e    | <id> | <highway> | <ref> |

        And the ways
            | nodes | highway   | name     | oneway |
            | cba   | trunk     | Main     | yes    |
            | def   | trunk     | Main     | yes    |
            | eb    | secondary | Farragut | no     |
            | bg    | secondary | Farragut | no     |

        When I route I should get
            | waypoints | route                  | turns                        | exits   |
            | d,g       | Main,Farragut,Farragut | depart,turn left,arrive      | <exits> |
            | d,f       | Main,Main              | depart,arrive                | ,       |
            | d,a       | Main,Main,Main         | depart,continue uturn,arrive | ,,      |

        Examples:
            | id  | highway                           | ref   | exits |
            | 101 | traffic_signals                   | 12    | ,12,  |
            | 101 | traffic_signals                   | 13    | ,,    |
            | 101 | traffic_signals                   |       | ,,    |
            | 101 | traffic_signals                   | 12;13 | ,,    |
            | 102 | traffic_signals                   | 12    | ,,    |
            | 102 | traffic_signals;motorway_junction | 12    | ,12,  |
