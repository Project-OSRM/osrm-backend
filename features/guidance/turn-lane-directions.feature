@routing @guidance @turn-lanes @4965
Feature: Turn directions from lane arrows

    Background:
        Given the profile "car"
        Given a grid size of 150 meters

    Scenario: Two signed turns where one exit appears to continue straight
        Given the node map
            """
            a b c
              d
            """

        And the ways
            | nodes | highway | turn:lanes:forward | turn:lanes:backward |
            | ab    | primary | left\|right        |                     |
            | bc    | primary |                    | left\|right\|right  |
            | bd    | primary |                    |                     |

        When I route I should get
            | waypoints | route    | turns                    | lanes                               |
            | a,c       | ab,bc,bc | depart,turn left,arrive  | ,left:true right:false,             |
            | a,d       | ab,bd,bd | depart,turn right,arrive | ,left:false right:true,             |
            | c,a       | bc,ab,ab | depart,turn right,arrive | ,left:false right:true right:true,  |
            | c,d       | bc,bd,bd | depart,turn left,arrive  | ,left:true right:false right:false, |

    Scenario Outline: Preserve straight guidance without two exclusive, ordered turn groups
        Given the node map
            """
            a b c
              d
            """

        And the ways
            | nodes | highway | turn:lanes:forward |
            | ab    | primary | <arrows>           |
            | bc    | primary |                    |
            | bd    | primary |                    |

        When I route I should get
            | waypoints | turns                           |
            | a,c       | depart,new name straight,arrive |
            | a,d       | depart,turn right,arrive        |

        Examples:
            | arrows            |
            |                   |
            | through\|right    |
            | right\|left       |
            | left;right        |
            | left\|none\|right |

    Scenario: Lane arrows cannot restore a prohibited exit
        Given the node map
            """
            a b c
              d
            """

        And the ways
            | nodes | highway | turn:lanes:forward |
            | ab    | primary | left\|right        |
            | bc    | primary |                    |
            | bd    | primary |                    |

        And the relations
            | type        | way:from | way:to | node:via | restriction   |
            | restriction | ab       | bd     | b        | no_right_turn |

        When I route I should get
            | waypoints | turns                           |
            | a,c       | depart,new name straight,arrive |

    # Reduced from the Munich example in #4965, based on OpenStreetMap contributors.
    # The right turn leaves at c. The other route crosses at e and f before joining at h.
    Scenario Outline: Englschalkinger Straße onto Effnerstraße
        Given the node locations
            | node | lat        | lon        |
            | a    | 48.1538008 | 11.6171143 |
            | b    | 48.1539119 | 11.6167574 |
            | c    | 48.1540909 | 11.6161390 |
            | d    | 48.1541022 | 11.6160450 |
            | e    | 48.1541050 | 11.6159649 |
            | f    | 48.1540996 | 11.6158503 |
            | g    | 48.1540748 | 11.6157342 |
            | h    | 48.1540052 | 11.6156085 |
            | i    | 48.1537705 | 11.6154193 |
            | j    | 48.1536743 | 11.6153395 |
            | k    | 48.1529932 | 11.6144940 |
            | l    | 48.1541445 | 11.6160578 |
            | m    | 48.1542121 | 11.6160380 |
            | n    | 48.1549533 | 11.6165814 |
            | o    | 48.1541615 | 11.6157300 |
            | p    | 48.1540077 | 11.6159031 |
            | q    | 48.1537672 | 11.6157894 |
            | r    | 48.1542413 | 11.6158084 |
            | s    | 48.1539112 | 11.6160500 |
            | 1    | 48.1538580 | 11.6168140 |
            | 2    | 48.1536830 | 11.6153440 |

        And the ways
            | nodes | highway        | oneway | name                   | lanes | turn:lanes         |
            | abc   | secondary      | yes    | Englschalkinger Straße | <num> | <arrows>           |
            | cde   | secondary      | yes    | Englschalkinger Straße | 2     |                    |
            | ef    | secondary      | yes    | Englschalkinger Straße | 2     | <crossing>         |
            | fgh   | secondary      | yes    | Englschalkinger Straße | 2     |                    |
            | clm   | secondary_link | yes    | Englschalkinger Straße | 1     |                    |
            | qpemn | primary        | yes    | Effnerstraße           | 2     |                    |
            | roh   | primary        | yes    | Effnerstraße           | 3     |                    |
            | hijk  | primary        | yes    | Effnerstraße           | 3     |                    |
            | rf    | secondary_link | yes    | Englschalkinger Straße | 1     |                    |
            | fp    | secondary_link | yes    | Englschalkinger Straße | 1     |                    |
            | ps    | secondary_link | yes    | Englschalkinger Straße | 1     |                    |

        And the relations
            | type        | way:from | way:to | node:via | restriction      |
            | restriction | cde      | ef     | e        | only_straight_on |
            | restriction | ef       | fgh    | f        | only_straight_on |
            | restriction | fgh      | hijk   | h        | only_left_turn   |

        When I route I should get
            | waypoints | turns                          |
            | 1,2       | depart,turn <direction>,arrive |
            | 1,n       | depart,turn right,arrive       |
            | d,2       | depart,turn straight,arrive    |

        Examples:
            | num | arrows                    | crossing         | direction |
            | 2   | left\|right               |                  | left      |
            | 3   | left\|none\|right         |                  | left      |
            | 3   | left\|left\|right         |                  | left      |
            | 3   | left\|none\|right         | through\|through | straight  |
            | 3   | through\|through\|right   |                  | straight  |
            | 3   | left;through\|none\|right |                  | straight  |
            | 3   |                           |                  | straight  |
