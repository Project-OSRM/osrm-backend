@routing @guidance
Feature: Exit Numbers and Names

    Background:
        Given the profile "car"
        Given a grid size of 10 meters

    Scenario: Exit number on the way after the motorway junction
        Given the node map
            """
            a . . b . c . . d
                    ` e . . f
            """

        And the nodes
            | node | highway           |
            | b    | motorway_junction |

        And the ways
            | nodes  | highway       | name     | junction:ref |
            | abcd   | motorway      | MainRoad |              |
            | be     | motorway_link | ExitRamp | 3            |
            | ef     | motorway_link | ExitRamp |              |

       When I route I should get
            | waypoints | route                      | turns                               | exits |
            | a,f       | MainRoad,ExitRamp,ExitRamp | depart,off ramp slight right,arrive | ,3,   |


    Scenario: Exit number on the way, motorway junction node tag missing, multiple numbers
        Given the node map
            """
            a . . b . c . . d
                    ` e . . f
            """

        And the ways
            | nodes  | highway       | name     | junction:ref |
            | abcd   | motorway      | MainRoad |              |
            | be     | motorway_link | ExitRamp | 10;12        |
            | ef     | motorway_link | ExitRamp |              |

       When I route I should get
            | waypoints | route                      | turns                               | exits    |
            | a,f       | MainRoad,ExitRamp,ExitRamp | depart,off ramp slight right,arrive | ,10; 12, |

       When I check step references in JSON and FlatBuffers
            | from | to | step | exits  | exit_refs   |
            | a    | f  | 1    | 10; 12 | ["10","12"] |
            | a    | f  | 2    |        |             |


    Scenario: Exit number on the ways after the motorway junction, multiple exits
        Given the node map
            """
            a . . b . c . . d
                    ` e . . f
                    ` g . . h
            """

        And the nodes
            | node | highway           |
            | b    | motorway_junction |

        And the ways
            | nodes  | highway       | name     | junction:ref |
            | abcd   | motorway      | MainRoad |              |
            | be     | motorway_link | ExitRamp | 3            |
            | ef     | motorway_link | ExitRamp |              |
            | bg     | motorway_link | ExitRamp | 3            |
            | gh     | motorway_link | ExitRamp |              |

       When I route I should get
            | waypoints | route                      | turns                               | exits |
            | a,f       | MainRoad,ExitRamp,ExitRamp | depart,off ramp slight right,arrive | ,3,   |
            | a,h       | MainRoad,ExitRamp,ExitRamp | depart,off ramp right,arrive        | ,3,   |



    # http://www.openstreetmap.org/way/417524818#map=17/37.38663/-121.97972
    Scenario: Exit 393 on Bayshore Freeway
        Given the node map
            """
            a
              ` b
                   ` c
                      .  ` d
                        f     ` e
            """

        And the nodes
            | node | highway           |
            | c    | motorway_junction |

        And the ways
            | nodes  | highway       | name             | junction:ref | oneway | destination                         |
            | abcde  | motorway      | Bayshore Freeway |              | yes    |                                     |
            | cf     | motorway_link |                  | 393          | yes    | Great America Parkway;Bowers Avenue |

       When I route I should get
            | waypoints | route                             | turns                               | exits    | destinations                                                               |
            | a,e       | Bayshore Freeway,Bayshore Freeway | depart,arrive                       | ,        | ,                                                                          |
            | a,f       | Bayshore Freeway,,                | depart,off ramp slight right,arrive | ,393,393 | ,Great America Parkway, Bowers Avenue,Great America Parkway, Bowers Avenue |

    Scenario Outline: Exit number on the median crossing of a divided highway
        Given the node map
            """
                    c f
                    | |
                    | |
            g-------b-e
                    | |
                    | |
                    a d
            """

        And the ways
            | nodes | highway   | name     | oneway | junction:ref |
            | cba   | trunk     | Main     | yes    |              |
            | def   | trunk     | Main     | yes    |              |
            | eb    | secondary | <median> | no     | 12           |
            | bg    | secondary | Farragut | no     | <next>       |

        When I route I should get
            | waypoints | route                  | turns                        | exits   |
            | d,g       | Main,Farragut,Farragut | depart,turn left,arrive      | <exits> |
            | d,f       | Main,Main              | depart,arrive                | ,       |
            | d,a       | Main,Main,Main         | depart,continue uturn,arrive | ,,      |

        Examples:
            | median   | next | exits    |
            | Farragut |      | ,12,     |
            | Farragut | 12B  | ,12B,12B |
            | Crossway |      | ,,       |

    Scenario Outline: Compare the exit numbers on consecutive ramp segments
        Given a grid size of 150 meters
        Given the node map
            """
            a-b-c
            """

        And the ways
            | nodes | highway       | name | junction:ref |
            | ab    | motorway_link |      | <first>      |
            | bc    | motorway_link |      | <second>     |

        When I route I should get
            | waypoints | turns   | exits   |
            | a,c       | <turns> | <exits> |

        Examples:
            | first  | second     | turns                           | exits                 |
            | 03;12A | 12A;03     | depart,arrive                   | 03; 12A,12A; 03       |
            | 03;12A | 12A; ;03   | depart,arrive                   | 03; 12A,12A; ; 03     |
            | 03;12A | 12A;03;03  | depart,arrive                   | 03; 12A,12A; 03; 03   |
            | 03;12A | 03         | depart,new name straight,arrive | 03; 12A,03,03         |
            | 03     | 03;12A     | depart,new name straight,arrive | 03,03; 12A,03; 12A    |
            | 03;12A | 03;12      | depart,new name straight,arrive | 03; 12A,03; 12,03; 12 |
            | 03     | 3          | depart,new name straight,arrive | 03,3,3                |
