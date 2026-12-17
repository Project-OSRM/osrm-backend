@routing @bicycle @train
Feature: Bike - Carrying bicycles on rail services
    # https://github.com/Project-OSRM/osrm-backend/issues/90
    Background:
        Given the profile "bicycle"

    Scenario Outline: Bike - Permission to carry bicycles belongs to the service
        Given the node map
            """
            a 1 b   c 2 d
            """

        And the nodes
            | node | public_transport | <service> |
            | b    | stop_position    | yes       |
            | c    | stop_position    | yes       |

        And the ways
            | nodes | highway     | railway | bicycle |
            | ab    | residential |         |         |
            | bc    | (nil)       | <track> | <way>   |
            | cd    | residential |         |         |

        And the relations
            | type   | route     | bicycle      | node:stop | way: |
            | <type> | <service> | <permission> | b,c       | bc   |

        When I route I should get
            | from | to | code    | modes   |
            | 1    | 2  | <code>  | <modes> |
            | 2    | 1  | NoRoute |         |

        Examples:
            | type  | service | track  | permission | way | code    | modes                         |
            | route | train   | rail   | yes        |     | Ok      | cycling,train,cycling,cycling |
            | route | subway  | subway | yes        |     | Ok      | cycling,train,cycling,cycling |
            | route | train   | rail   | no         |     | NoRoute |                               |
            | route | train   | rail   |            |     | NoRoute |                               |
            | route | subway  | subway | limited    |     | NoRoute |                               |
            | route | train   | rail   | yes        | no  | NoRoute |                               |
            | route | bus     | rail   | yes        |     | NoRoute |                               |
            | route | subway  | rail   | yes        |     | NoRoute |                               |
            | site  | train   | rail   | yes        |     | NoRoute |                               |

    Scenario: Bike - Only stops connect a service to the street network
        Given the node map
            """
            a 1 b   x   c 2 d
                    |
                    3
                    |
                    e
            """

        And the nodes
            | node | railway        |
            | x    | level_crossing |

        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | xb    | (nil)       | rail    |
            | xc    | (nil)       | rail    |
            | cd    | residential |         |
            | xe    | residential |         |

        And the relations
            | type  | route | bicycle | node:stop | way:  |
            | route | train | yes     | b,c       | xb,xc |

        When I route I should get
            | from | to | code    | modes                         |
            | 1    | 2  | Ok      | cycling,train,cycling,cycling |
            | 2    | 1  | NoRoute |                               |
            | 3    | 2  | NoRoute |                               |
            | 1    | 3  | NoRoute |                               |

    Scenario: Bike - Opposite services keep their track geometry and stop order
        Given the node map
            """
                    x
            a 1 b       c   d 2 e
                        |
                        3
                        |
                        f
            """

        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | dcxb  | (nil)       | rail    |
            | de    | residential |         |
            | cf    | residential |         |

        And the relations
            | type  | route | bicycle | node:stop | way: |
            | route | train | yes     | b,c,d     | dcxb |
            | route | train | yes     | d,c,b     | dcxb |

        And the query options
            | annotations | nodes |

        When I route I should get
            | from | to | code | a:nodes |
            | 1    | 2  | Ok   | abxcde  |
            | 2    | 1  | Ok   | edcxba  |
            | 1    | 3  | Ok   | abxcf   |
            | 3    | 2  | Ok   | fcde    |

    Scenario Outline: Bike - A connection needs accessible, continuous tracks between served stops
        Given the node map
            """
            a 1 b   x   y   c 2 d
            """

        And the ways
            | nodes | highway     | railway | bicycle:forward |
            | ab    | residential |         |                 |
            | bx    | (nil)       | rail    | <access>        |
            | xy    | (nil)       | rail    |                 |
            | yc    | (nil)       | rail    |                 |
            | cd    | residential |         |                 |

        And the relations
            | type  | route | bicycle | node:stop | way:     |
            | route | train | yes     | <stops>   | <tracks> |

        When I route I should get
            | from | to | code    |
            | 1    | 2  | NoRoute |

        Examples:
            | access | stops | tracks   |
            |        | b,c   | bx,yc    |
            |        | b     | bx,xy,yc |
            | no     | b,c   | bx,xy,yc |

    Scenario Outline: Bike - A separately routable track member keeps the service connected
        Given the node map
            """
            a 1 b   x   y   c 2 d
                    |
                    3
                    |
                    e
            """

        And the ways
            | nodes | highway   | railway | bicycle   |
            | ab    | primary   |         |           |
            | bx    | (nil)     | rail    |           |
            | xy    | <highway> | rail    | <bicycle> |
            | yc    | (nil)     | rail    |           |
            | cd    | primary   |         |           |
            | xe    | primary   |         |           |

        And the relations
            | type  | route | bicycle | node:stop | way:     |
            | route | train | yes     | b,c       | bx,xy,yc |

        When I route I should get
            | from | to | code    | modes                         |
            | 1    | 2  | Ok      | cycling,train,cycling,cycling |
            | 2    | 1  | NoRoute |                               |
            | 3    | 2  | NoRoute |                               |

        Examples:
            | highway     | bicycle |
            | (nil)       | yes     |
            | residential |         |

    Scenario: Bike - The only service runs from the higher stop ID to the lower one
        Given the node map
            """
            a 1 b   x   c 2 d
            """

        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | bxc   | (nil)       | rail    |
            | cd    | residential |         |

        And the relations
            | type  | route | bicycle | node:stop | way: |
            | route | train | yes     | c,b       | bxc  |

        When I route I should get
            | from | to | code    | modes                         |
            | 1    | 2  | NoRoute |                               |
            | 2    | 1  | Ok      | cycling,train,cycling,cycling |

    Scenario: Bike - A missing geometry node invalidates only its service leg
        Given the node map
            """
            a 1 b   x   c   d 2 e
                        |
                        3
                        |
                        f
            """

        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | bxcd  | (nil)       | rail    |
            | de    | residential |         |
            | cf    | residential |         |

        And the relations
            | type  | route | bicycle | node:stop | way: |
            | route | train | yes     | b,c,d     | bxcd |

        And node "x" is removed from OSM data
        When I route I should get
            | from | to | code    | modes                         |
            | 1    | 2  | NoRoute |                               |
            | 3    | 2  | Ok      | cycling,train,cycling,cycling |

    Scenario: Bike - The public transport switch disables relation-based travel
        Given the profile file "bicycle" initialized with
        """
        profile.use_public_transport = false
        """

        Given the node map
            """
            a 1 b   c 2 d
            """

        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | bc    | (nil)       | rail    |
            | cd    | residential |         |

        And the relations
            | type  | route | bicycle | node:stop | way: |
            | route | train | yes     | b,c       | bc   |

        When I route I should get
            | from | to | code    |
            | 1    | 2  | NoRoute |

    Scenario: Bike - Usable stops after an unavailable track member
        Given the node map
            """
            p   q   a 1 b   c 2 d
            """

        And the ways
            | nodes | highway     | railway | access  |
            | pq    | (nil)       | rail    | private |
            | ab    | residential |         |         |
            | bc    | (nil)       | rail    |         |
            | cd    | residential |         |         |

        And the relations
            | type  | route | bicycle | node:stop | way:  |
            | route | train | yes     | p,b,c     | pq,bc |

        When I route I should get
            | from | to | code    | modes                         |
            | 1    | 2  | Ok      | cycling,train,cycling,cycling |
            | 2    | 1  | NoRoute |                               |
