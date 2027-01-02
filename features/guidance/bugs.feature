@routing @guidance
Feature: Features related to bugs

    Background:
        Given the profile "car"
        Given a grid size of 5 meters

    @2852
    Scenario: Loop
        Given the node map
            """
            a 1   g     b


            e           f

                        2
            d     h     c
            """

        And the ways
            | nodes | name   | oneway |
            | agb   | top    | yes    |
            | bfc   | right  | yes    |
            | chd   | bottom | yes    |
            | dea   | left   | yes    |

        And the nodes
            | node | highway         |
            | g    | traffic_signals |
            | f    | traffic_signals |
            | h    | traffic_signals |
            | e    | traffic_signals |

        When I route I should get
            | waypoints | route     | turns         |
            | 1,2       | top,right | depart,arrive |

    @3156
    Scenario: Incorrect lanes tag
        Given the node map
            """
            a b
            """

        And the ways
            | nodes | lanes |
            | ab    | 1; 2  |

        And the data has been saved to disk
        When I try to run "osrm-extract {osm_file} --profile {profile_file}"
        Then it should exit successfully

    @3418
    Scenario: Bearings should be between 0-359
        Given the node locations
            | node | lon          | lat        |
            | a    | -122.0232176 | 37.3282203 |
            | b    | -122.0232199 | 37.3302422 |
            | c    | -122.0232252 | 37.3312787 |

        And the ways
            | nodes | name               | highway     |
            | ab    | Pear to Merrit     | residential |
            | bc    | Merritt to Apricot | residential |

        When I route I should get
            | waypoints | route | intersections  |
            | a,c       | Pear to Merrit,Merritt to Apricot,Merritt to Apricot | true:0;true:0 false:180;true:180  |


    # https://github.com/Project-OSRM/osrm-backend/issues/6373
    Scenario: Segregated intersection with no second intersection turns
        Given the node map
            """
                a  b
                |  |
             c--d--e--f
                |  |
             g--h--i--j

            """

        And the ways
            | nodes | oneway | lanes | turn:lanes                         |
            | dc    | yes    |  4    |                                    |
            | ed    | yes    |  4    |                                    |
            | fe    | yes    |  3    |                                    |
            | gh    | yes    |  4    | left\|left\|through\|through;right |
            | hi    | yes    |  2    |                                    |
            | ij    | yes    |  3    |                                    |
            | ie    | yes    |  4    |                                    |
            | eb    | yes    |  2    |                                    |
            | ad    | yes    |  4    | reverse\|right\|right\|right       |
            | dh    | yes    |       |                                    |

        And the relations
            | type        | way:from | way:to | node:via | restriction  |
            | restriction | dh       | hi     | h        | no_left_turn |

        And the data has been saved to disk
        When I try to run "osrm-extract {osm_file} --profile {profile_file}"
        Then it should exit successfully

    @7117
    Scenario: Preserve incoming and outgoing indices at narrow forks
        Given the node locations
            | node | id | lon       | lat      |
            | a    |  1 | 15.0      | 1.0      |
            | b    |  2 | 14.987998 | 1.0      |
            | c    |  3 | 15.006884 | 1.00983  |
            | d    |  4 | 15.007323 | 1.009507 |
            | e    |  5 | 15.007553 | 1.009326 |
            | f    | 11 | 15.04     | 1.0      |
            | g    | 12 | 15.027998 | 1.0      |
            | h    | 13 | 15.046884 | 1.00983  |
            | i    | 14 | 15.047323 | 1.009507 |
            | j    | 15 | 15.047553 | 1.009326 |
            | k    | 21 | 10.105    | 1.0      |
            | l    | 22 | 10.096999 | 1.0      |
            | m    | 23 | 10.10514  | 1.007999 |
            | n    | 24 | 10.105558 | 1.007981 |

        And the ways
            | nodes | highway     | name      | oneway |
            | ab    | residential | Approach  |        |
            | ca    | residential | Adjacent  | yes    |
            | ad    | residential | Chosen    |        |
            | ae    | residential | Rightmost |        |
            | fg    | residential | Approach  |        |
            | hf    | residential | Adjacent  | yes    |
            | fi    | residential | Chosen    |        |
            | jf    | residential | Rightmost | yes    |
            | kl    | residential | Approach  |        |
            | mk    | residential | Adjacent  | yes    |
            | kn    | residential | Chosen    |        |

        When I check the intersection indices on these routes
            | from | to | via | in | out |
            | d    | b  | a   | 1  | 3   |
            | g    | i  | f   | 3  | 1   |
            | l    | n  | k   | 2  | 1   |
