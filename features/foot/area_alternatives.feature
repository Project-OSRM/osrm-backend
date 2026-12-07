@routing @foot @area @alternative
Feature: Foot - Alternatives for a leg across a pedestrian area

    # A leg that begins and ends on one plaza is answered with the geodesic across the plaza.
    # Every alternative of such a request runs between the same two coordinates, so each
    # would be overwritten with that same line.  The geodesic is the shortest path through
    # the plaza, so the request has one route and no alternative.

    Background:
        Given the profile "foot_area"
        Given a grid size of 50 meters
        Given the query options
            | alternatives | true |

    Scenario: Foot - No duplicate alternatives between two points on one plaza
        Given the node map
            """
              n-----m
              |     |
            e-a-----b-f
              |     |
              | x y |
            h-d-----c-g
              |     |
              o-----p
            """

        And the ways
            | nodes | highway    | area | name  |
            | abcda | pedestrian | yes  | Plaza |
            | anmb  | footway    |      | North |
            | dopc  | footway    |      | South |
            | ea    | footway    |      | A     |
            | bf    | footway    |      | B     |
            | hd    | footway    |      | C     |
            | cg    | footway    |      | D     |

        When I route I should get
            | from | to | distance | alternative |
            | x    | y  | 50.1m    |             |
            | y    | x  | 50.1m    |             |
