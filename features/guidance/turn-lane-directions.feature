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
