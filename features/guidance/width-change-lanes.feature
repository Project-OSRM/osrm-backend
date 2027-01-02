@routing @guidance @turn-lanes
Feature: Turn lanes across consecutive changes in road width

    Scenario Outline: A left turn retains its lane guidance with <order> approach node IDs
        Given the profile "car"
        Given a grid size of 15 meters
        Given the node map
            """
                    g
            a b c d e f
            """
        And the nodes
            | node | id  |
            | a    | <a> |
            | b    | <b> |
            | c    | <c> |
            | d    | <d> |
            | e    | <e> |
        And the ways
            | nodes | highway | name | oneway | lanes | width | turn:lanes    |
            | ab    | primary | Main | yes    | 2     | 7     | left\|through |
            | bc    | primary | Main | yes    | 2     | 7.5   |               |
            | cd    | primary | Main | yes    | 2     | 8     |               |
            | de    | primary | Main | yes    | 2     | 8.5   |               |
            | ef    | primary | Main | yes    |       |       |               |
            | eg    | primary | Exit | yes    |       |       |               |
        When I route I should get
            | waypoints | turns                   | lanes                      |
            | a,g       | depart,turn left,arrive | ,left:true straight:false, |

        Examples:
            | order      | a   | b   | c   | d   | e   |
            | ascending  | 101 | 102 | 103 | 104 | 105 |
            | descending | 105 | 104 | 103 | 102 | 101 |
